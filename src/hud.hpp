#pragma once

#include "measure.hpp"
#include <cairo.h>
#include <optional>

namespace ql {
std::optional<Direction> axisAt(const View& view, glm::vec2 p);
void drawHud(cairo_t* cr, const View& view, Measure mode, Units units);
} // namespace ql
