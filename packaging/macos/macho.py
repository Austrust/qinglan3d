"""Copy only the arm64 Mach-O dependency closure and make its load commands local."""
from pathlib import Path
import re
import shutil
import subprocess


def output(*args):
    return subprocess.check_output(args, text=True).strip()


def run(*args):
    subprocess.run(args, check=True)


def inspect(path):
    # otool -L also prints the image's own install name. Read the typed load
    # commands to distinguish it from weak, re-exported and ordinary imports.
    text = output('otool', '-arch', 'arm64', '-l', path)
    dependencies, rpaths, identity = [], [], None
    for command in text.split('Load command ')[1:]:
        kind = re.search(r'\bcmd\s+(LC_\w+)', command)[1]
        if kind == 'LC_RPATH':
            rpaths.append(re.search(r'\bpath (.+) \(offset \d+\)', command)[1])
        elif kind.endswith('_DYLIB'):
            name = re.search(r'\bname (.+) \(offset \d+\)', command)[1]
            if kind == 'LC_ID_DYLIB':
                identity = name
            else:
                dependencies.append(name)
    minimum = re.search(r'\bminos\s+([0-9.]+)', text)
    if not minimum or not dependencies:
        raise RuntimeError(f'Expected a dynamically linked macOS arm64 image: {path}')
    return dependencies, rpaths, identity, tuple(map(int, minimum[1].split('.')))


def system(name):
    # The dyld shared cache can satisfy these even without on-disk files.
    return name.startswith(('/System/Library/', '/usr/lib/'))


class Bundle:
    def __init__(self, contents, build, prefix):
        self.binaries = contents / 'MacOS'
        self.frameworks = contents / 'Frameworks'
        self.binaries.mkdir(parents=True)
        self.frameworks.mkdir()
        self.build = build
        self.prefix = prefix
        self.copied = {}
        self.minimum = (11, 0)

    def resolve(self, name, source, rpaths):
        if name.startswith('@rpath/'):
            candidates = [directory / name[7:] for directory in (*rpaths, source.parent, self.prefix / 'lib')]
        else:
            candidates = [self.expand(name, source)]
        for path in candidates:
            if path.is_absolute() and path.is_file():
                return path.resolve()
        raise RuntimeError(f'Cannot resolve {name} required by {source}')

    def expand(self, path, source):
        return Path(path.replace('@loader_path', str(source.parent)).replace('@executable_path', str(self.build)))

    def add(self, source, *, executable=False, inherited=()):
        source = source.resolve(strict=True)
        if source in self.copied:
            return self.copied[source]
        deps, paths, identity, minimum = inspect(source)
        self.minimum = max(self.minimum, minimum)
        target = (self.binaries if executable else self.frameworks) / Path(identity or source).name
        if target.exists():
            raise RuntimeError(f'Duplicate install name for {source}: {target.name}')
        self.copied[source] = target  # Also terminates dependency cycles.
        if output('lipo', '-archs', source) == 'arm64':
            shutil.copyfile(source, target)
        else:
            run('lipo', source, '-thin', 'arm64', '-output', target)
        target.chmod(0o755)

        # Both executables live together and supply the sole runpath for their
        # entire dependency trees, including GTK modules opened with dlopen.
        search = tuple(self.expand(path, source) for path in paths) + inherited
        changes = []
        if identity:
            changes += ['-id', '@rpath/' + target.name]
        for path in dict.fromkeys(paths):
            changes += ['-delete_rpath', path]
        if executable:
            changes += ['-add_rpath', '@executable_path/../Frameworks']
        for dep in deps:
            if not system(dep):
                library = self.add(self.resolve(dep, source, search), inherited=search)
                new = '@rpath/' + library.name
                if dep != new:
                    changes += ['-change', dep, new]
        if changes:
            run('install_name_tool', *changes, target)
        return target

    def verify(self):
        for target in self.copied.values():
            deps, rpaths, identity, _ = inspect(target)
            expected = ['@executable_path/../Frameworks'] if target.parent == self.binaries else []
            if rpaths != expected or (identity and identity != '@rpath/' + target.name):
                raise RuntimeError(f'Unexpected install name or runpath in {target}: {identity}, {rpaths}')
            for name in deps:
                if not system(name):
                    lib = self.frameworks / Path(name).name
                    if name != '@rpath/' + lib.name or not lib.is_file():
                        raise RuntimeError(f'External or missing dependency in {target}: {name}')
