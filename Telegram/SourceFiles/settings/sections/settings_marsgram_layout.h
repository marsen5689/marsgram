#pragma once

#include "data/data_marsgram_layout.h"

namespace Ui {
class GenericBox;
} // namespace Ui

namespace Settings {

void MarsgramLayoutBox(
	not_null<Ui::GenericBox*> box,
	not_null<Main::Session*> session,
	Data::MarsgramLayout layout,
	const QString &title);

} // namespace Settings
