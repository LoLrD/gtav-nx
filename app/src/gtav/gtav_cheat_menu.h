#pragma once

#include <string>

namespace rex::ui {
class ImGuiDrawer;
}

void GtavInstallCheatMenu(rex::ui::ImGuiDrawer* drawer);
std::string GtavTakeMenuCommand();
void GtavMenuKey(const std::string& name);
