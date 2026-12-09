/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "boxes/filters/smart_tabs_box.h"

#include "data/data_smart_tabs.h"
#include "dialogs/dialogs_smart_tabs_strip.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "ui/filter_icon_panel.h"
#include "ui/filter_icons.h"
#include "ui/layers/generic_box.h"
#include "ui/painter.h"
#include "ui/vertical_list.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/checkbox.h"
#include "window/window_session_controller.h"
#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_settings.h"

namespace {

struct State final {
	std::vector<Data::SmartTabSettings> list;
	std::vector<QPointer<Ui::AbstractButton>> icons;
	base::unique_qptr<Ui::FilterIconPanel> panel;
	int editing = -1;
};

void ShowIconPanel(
		not_null<Ui::GenericBox*> box,
		not_null<State*> state,
		not_null<Ui::AbstractButton*> icon,
		Fn<void(Ui::FilterIcon)> chosen) {
	const auto parent = box->parentWidget();
	if (!parent) {
		return;
	}
	if (!state->panel) {
		state->panel = base::make_unique_q<Ui::FilterIconPanel>(parent);
		const auto panel = state->panel.get();
		panel->chosen(
		) | rpl::on_next([=](Ui::FilterIconChosen data) {
			chosen(data.icon);
			panel->hideAnimated();
		}, panel->lifetime());
	}
	const auto panel = state->panel.get();
	icon->installEventFilter(panel);

	const auto padding = panel->innerPadding();
	const auto below = parent->mapFromGlobal(
		icon->mapToGlobal(QPoint(0, icon->height())));
	auto x = below.x() - padding.left();
	auto y = below.y() - padding.top();
	if (y + panel->height() > parent->height()) {
		const auto above = parent->mapFromGlobal(
			icon->mapToGlobal(QPoint()));
		y = above.y() - panel->height() + padding.bottom();
	}
	x = std::clamp(x, 0, std::max(0, parent->width() - panel->width()));
	y = std::clamp(y, 0, std::max(0, parent->height() - panel->height()));
	panel->move(x, y);
	panel->showAnimated();
}

} // namespace

void SmartTabsBox(
		not_null<Ui::GenericBox*> box,
		not_null<Window::SessionController*> controller) {
	const auto session = &controller->session();
	const auto state = box->lifetime().make_state<State>();
	state->list = Data::SmartTabsList(session);

	box->setTitle(tr::lng_smart_tabs_title());
	box->setWidth(st::boxWideWidth);

	const auto container = box->verticalLayout();
	const auto save = [=] {
		Data::SetSmartTabsList(session, state->list);
	};

	const auto enabled = container->add(object_ptr<Ui::SettingsButton>(
		container,
		tr::lng_smart_tabs_enable(),
		st::settingsButtonNoIcon));
	enabled->toggleOn(rpl::single(Data::SmartTabsEnabled(session)));
	enabled->toggledChanges(
	) | rpl::on_next([=](bool toggled) {
		Data::SetSmartTabsEnabled(session, toggled);
	}, enabled->lifetime());

	const auto archive = container->add(object_ptr<Ui::SettingsButton>(
		container,
		tr::lng_smart_tabs_archive(),
		st::settingsButtonNoIcon));
	archive->toggleOn(rpl::single(Data::SmartTabsIncludeArchive(session)));
	archive->toggledChanges(
	) | rpl::on_next([=](bool toggled) {
		Data::SetSmartTabsIncludeArchive(session, toggled);
	}, archive->lifetime());

	Ui::AddSkip(container);
	Ui::AddDivider(container);
	Ui::AddSkip(container);
	Ui::AddSubsectionTitle(container, tr::lng_smart_tabs_categories());

	const auto chosen = [=](Ui::FilterIcon icon) {
		const auto index = state->editing;
		if (index < 0 || index >= int(state->list.size())) {
			return;
		}
		state->list[index].icon = icon;
		save();
		if (const auto button = state->icons[index].data()) {
			button->update();
		}
	};

	const auto iconWidth = st::settingsButton.padding.left();
	for (auto i = 0; i != int(state->list.size()); ++i) {
		const auto tab = state->list[i].tab;
		const auto button = container->add(object_ptr<Ui::SettingsButton>(
			container,
			rpl::single(Data::SmartTabTitle(tab)),
			st::settingsButton));

		const auto check = Ui::CreateChild<Ui::Checkbox>(
			button,
			QString(),
			state->list[i].enabled,
			st::defaultBoxCheckbox);
		check->checkedChanges(
		) | rpl::on_next([=](bool checked) {
			state->list[i].enabled = checked;
			save();
		}, check->lifetime());
		button->setClickedCallback([=] {
			check->setChecked(!check->checked());
		});

		const auto icon = Ui::CreateChild<Ui::AbstractButton>(button);
		state->icons.push_back(icon);
		button->sizeValue(
		) | rpl::on_next([=](QSize size) {
			icon->setGeometry(0, 0, iconWidth, size.height());
			check->moveToRight(
				st::settingsButton.padding.right(),
				(size.height() - check->height()) / 2,
				size.width());
		}, icon->lifetime());
		icon->paintRequest(
		) | rpl::on_next([=] {
			auto p = QPainter(icon);
			const auto normal = Dialogs::SmartTabIcon(
				state->list[i].tab,
				state->list[i].icon);
			normal->paint(
				p,
				(icon->width() - normal->width()) / 2,
				(icon->height() - normal->height()) / 2,
				icon->width(),
				st::windowActiveTextFg->c);
		}, icon->lifetime());
		icon->setClickedCallback([=] {
			state->editing = i;
			ShowIconPanel(box, state, icon, chosen);
		});
	}

	Ui::AddSkip(container);
	Ui::AddDividerText(container, tr::lng_smart_tabs_about());

	box->addButton(tr::lng_close(), [=] { box->closeBox(); });
}
