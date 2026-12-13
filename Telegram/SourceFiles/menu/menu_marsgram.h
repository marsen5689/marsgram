#pragma once

#include "ui/widgets/popup_menu.h"

namespace Main {
class Session;
} // namespace Main

namespace Menu {

void AddMarsgramAction(
	not_null<Ui::PopupMenu*> menu,
	not_null<Main::Session*> session,
	const QString &key,
	base::unique_qptr<Ui::Menu::ItemBase> item);
void AddMarsgramAction(
	not_null<Ui::PopupMenu*> menu,
	not_null<Main::Session*> session,
	const QString &key,
	const QString &text,
	Fn<void()> callback,
	const style::icon *icon);

} // namespace Menu
