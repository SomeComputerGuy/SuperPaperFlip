// SPDX-License-Identifier: MPL-2.0
// What the graphics driver can do, as text: what this renderer needs and what it could use. After gfx::init().
#pragma once
#include <string>

std::string device_report();
// What is missing that the renderer cannot do without, one line each; empty: nothing.
std::string device_lacks();
