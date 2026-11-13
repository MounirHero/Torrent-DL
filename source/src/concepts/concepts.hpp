// ps5-homebrew-ui - Factory delle UI disponibili: solo PS Play.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "app/concept.hpp"

#include <memory>

namespace hui::concepts
{

std::unique_ptr<app::Concept> make_psplay(app::Context &context);

} // namespace hui::concepts
