#pragma once

#include <string>

namespace rex::ui {
class ImGuiDrawer;
}

void GtavSetCheatMenuRows();
void GtavInstallCheatMenu(rex::ui::ImGuiDrawer* drawer);
std::string GtavMenuCommand();
void GtavDropMenuCommand();
void GtavMenuKey(const std::string& name);

#include "online/online.h"
