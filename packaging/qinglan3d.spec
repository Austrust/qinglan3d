Name:           qinglan3d
Version:        0.4.0
Release:        1%{?dist}
Summary:        Offline 3D CAD and mesh viewer with a Chinese user interface
Summary(zh_CN): 轻览 3D 离线机械模型与装配查看器
License:        LicenseRef-Qinglan3D AND MIT
URL:            https://github.com/Austrust/qinglan3d
Source0:        %{url}/releases/download/v%{version}/%{name}-%{version}-source.tar.gz
ExclusiveArch:  x86_64

BuildRequires:  cmake gcc-c++ make ninja-build pkgconf-pkg-config python3
BuildRequires:  gtk3-devel libepoxy-devel glm-devel mesa-libGLU-devel librsvg2-devel
BuildRequires:  opencascade-devel assimp-devel tbb-devel libarchive-devel
BuildRequires:  pugixml-devel zlib-ng-compat-devel desktop-file-utils
Requires:       shared-mime-info hicolor-icon-theme glycin-loaders
Recommends:     google-noto-sans-cjk-vf-fonts mesa-dri-drivers desktop-file-utils

%description
Open local STEP, STL, IGES, SOLIDWORKS display meshes and other 3D files.
Inspect assemblies with clipping, measurement, exploded views and STL export.

%description -l zh_CN
打开 STEP、STL、IGES 以及 SOLIDWORKS 保存的显示网格等三维文件。
支持装配树、剖切、尺寸测量、爆炸视图、网格分割和 STL 导出。

%prep
%autosetup

%build
%cmake -DCMAKE_SKIP_RPATH=YES -DBUILD_TESTING=ON
%cmake_build

%install
%cmake_install
desktop-file-validate %{buildroot}%{_datadir}/applications/%{name}.desktop

%check
%ctest
test "$(%{buildroot}%{_bindir}/%{name} --version)" = '%{name} %{version}'
%{buildroot}%{_bindir}/%{name} --no-cache --inspect --sample

%files
%license packaging/copyright
%{_bindir}/%{name}
%{_bindir}/%{name}-reader
%{_datadir}/%{name}/
%{_datadir}/applications/%{name}.desktop
%{_datadir}/icons/hicolor/scalable/apps/%{name}.svg
%{_datadir}/mime/packages/%{name}.xml
%doc %{_docdir}/%{name}/

%changelog
* Mon Dec 28 2026 Qinglan 3D <135037522+Austrust@users.noreply.github.com> - 0.4.0-1
- Group viewer commands, add a navigation cube and show dimensions in a resizable assembly panel.

* Sun Dec 27 2026 Qinglan 3D <135037522+Austrust@users.noreply.github.com> - 0.3.0-1
- Share the model reader and viewer across Linux, Windows and macOS.

* Sun Dec 27 2026 Qinglan 3D <135037522+Austrust@users.noreply.github.com> - 0.2.1-1
- Orbit about the pointer hit and show diameter and radius together.

* Sun Dec 27 2026 Qinglan 3D <135037522+Austrust@users.noreply.github.com> - 0.2.0-1
- Measure edge length, surface area, minimum gaps and XYZ components.

* Sun Dec 27 2026 Qinglan 3D <135037522+Austrust@users.noreply.github.com> - 0.1.1-1
- Build and test the viewer and the model reader on Fedora 45.
