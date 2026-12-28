#include "hud.hpp"
#include <cassert>

using namespace ql;
using glm::vec2;

namespace {
void navigation(int width,int height) {
    View v;
    v.resize(width,height);
    const float scale=v.navigationScale();
    const auto corner=[=](float left,float down){return vec2(width-left*scale,down*scale);};
    const auto axis=[=](float right,float up){return vec2(right*scale,height-up*scale);};
    assert(!axisAt(v,corner(66,44)));
    Document doc;
    v.reset(&doc);
    assert(axisAt(v,corner(112,24))==Direction::Iso);
    assert(axisAt(v,corner(66,44))==Direction::Top);
    assert(axisAt(v,corner(84,74))==Direction::Front);
    assert(axisAt(v,corner(48,74))==Direction::Right);
    assert(axisAt(v,corner(66,64))); // All three faces share this corner.
    assert(!axisAt(v,corner(14,64)));
    assert(!axisAt(v,vec2(width,height)*.5f));
    assert(axisAt(v,axis(90,40))==Direction::Right);
    assert(axisAt(v,axis(90,76))==Direction::Back);
    assert(axisAt(v,axis(58,95))==Direction::Top);
    assert(axisAt(v,axis(37,70))==Direction::Left);
    assert(axisAt(v,axis(37,46))==Direction::Front);
    assert(axisAt(v,axis(58,34))==Direction::Bottom);
    for (auto d:{Direction::Top,Direction::Front,Direction::Right,
                 Direction::Left,Direction::Back,Direction::Bottom}) {
        v.orient(d);
        assert(axisAt(v,corner(66,64))==d);
        assert(axisAt(v,axis(58,58))==d); // Near and far endpoints coincide.
        assert(axisAt(v,corner(112,24))==Direction::Iso);
    }
}
}

int main() {
    navigation(1076,755);
    navigation(640,430);
    navigation(380,310);
}
