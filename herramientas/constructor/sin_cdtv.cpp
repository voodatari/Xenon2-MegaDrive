// SPDX-License-Identifier: GPL-3.0-or-later
// El importador viene del port de PC, que además admite la versión de CDTV. Para la Mega Drive solo vale la de
// disquetes: estas funciones ocupan su sitio.
#include "import/cdtv_game.h"

namespace x2::import {
bool diagnose_cdtv(const std::string&, std::vector<std::string>&) { return false; }
int import_cdtv_game_cli(const std::string&, const std::string&) { return 3; }
bool manifest_is_cdtv(const std::string&) { return false; }
bool verify_cdtv_assets(const std::string&, const std::string&, std::string&) { return false; }
}  // namespace x2::import
