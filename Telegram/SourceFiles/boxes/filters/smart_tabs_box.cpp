/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "boxes/filters/smart_tabs_box.h"

#include "data/data_smart_tabs.h"
#include "data/data_peer.h"
#include "dialogs/dialogs_smart_tabs_strip.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "storage/storage_account.h"
#include "ui/filter_icon_panel.h"
#include "ui/filter_icons.h"
#include "ui/layers/generic_box.h"
#include "ui/painter.h"
#include "ui/vertical_list.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/color_editor.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/ui_utility.h"
#include "window/window_session_controller.h"
#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_settings.h"

namespace {

struct State final {
	std::vector<Data::SmartTabSettings> list;
	std::vector<QPointer<Ui::AbstractButton>> icons;
	std::vector<Ui::Checkbox*> checks;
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

using Session = not_null<Main::Session*>;

constexpr auto kRecentColors = "marsgram_label_recent_colors"_cs;
constexpr auto kColumns = 8;
constexpr QRgb kLabelPalette[] = {
	0xfca5a5, 0xfdba74, 0xfde047, 0x86efac, 0x5eead4, 0x93c5fd, 0xc4b5fd, 0xf9a8d4,
	0xef4444, 0xf97316, 0xeab308, 0x22c55e, 0x14b8a6, 0x3b82f6, 0x8b5cf6, 0xec4899,
	0xb91c1c, 0xc2410c, 0xa16207, 0x15803d, 0x0f766e, 0x1d4ed8, 0x6d28d9, 0xbe185d,
};

QColor LabelInk(QColor color) {
	return (color.red() * 299 + color.green() * 587 + color.blue() * 114 > 150000)
		? QColor(Qt::black)
		: QColor(Qt::white);
}

void AddLabelPalette(
		not_null<Ui::GenericBox*> box,
		const std::vector<QColor> &colors,
		not_null<rpl::variable<QColor>*> selected) {
	const auto count = int(colors.size());
	auto row = object_ptr<Ui::RpWidget>(box);
	row->resize(0, st::chatLabelCell * ((count + kColumns - 1) / kColumns));
	const auto grid = box->addRow(std::move(row));
	for (auto i = 0; i < count; ++i) {
		const auto tint = colors[i];
		const auto button = Ui::CreateChild<Ui::AbstractButton>(grid);
		button->setAccessibleName(tint.name());
		grid->widthValue() | rpl::on_next([=](int width) {
			const auto column = i % kColumns;
			const auto left = width * column / kColumns;
			button->resize(width * (column + 1) / kColumns - left, st::chatLabelCell);
			button->moveToLeft(left, (i / kColumns) * st::chatLabelCell, width);
		}, button->lifetime());
		button->setClickedCallback([=] { *selected = tint; });
		selected->changes() | rpl::on_next([=] { button->update(); }, button->lifetime());
		button->paintRequest() | rpl::on_next([=] {
			auto p = QPainter(button);
			p.setRenderHint(QPainter::Antialiasing);
			const auto center = button->rect().center();
			const auto radius = std::min(st::chatLabelDot, button->width()) / 2;
			p.setPen(Qt::NoPen);
			p.setBrush(tint);
			p.drawEllipse(center, radius, radius);
			if (selected->current().rgb() == tint.rgb()) {
				p.setPen(QPen(LabelInk(tint), st::chatLabelStroke, Qt::SolidLine, Qt::RoundCap));
				const auto mid = center + QPoint(-radius / 8, radius / 3);
				p.drawLine(center - QPoint(radius / 2, 0), mid);
				p.drawLine(mid, center + QPoint(radius / 2, -radius / 3));
			}
		}, button->lifetime());
	}
}

void EditLabelBox(
		not_null<Ui::GenericBox*> box,
		not_null<Window::SessionController*> controller,
		int id,
		PeerData *peer) {
	const auto session = &controller->session();
	box->setTitle(tr::lng_marsgram_labels());
	const auto &labels = Data::ChatLabels(session);
	const auto found = ranges::find(labels, id, &Data::ChatLabel::id);
	const auto name = box->addRow(object_ptr<Ui::InputField>(
		box, st::defaultInputField, tr::lng_settings_name_label(),
		found == end(labels) ? QString() : found->title));
	name->setMaxLength(32);
	const auto selected = box->lifetime().make_state<rpl::variable<QColor>>(
		found == end(labels) ? QColor::fromRgb(kLabelPalette[13]) : found->color);
	auto sample = object_ptr<Ui::RpWidget>(box);
	sample->resize(0, st::chatLabelCell);
	const auto preview = box->addRow(std::move(sample));
	name->changes() | rpl::on_next([=] { preview->update(); }, preview->lifetime());
	selected->changes() | rpl::on_next([=] { preview->update(); }, preview->lifetime());
	preview->paintRequest() | rpl::on_next([=] {
		auto p = QPainter(preview);
		p.setRenderHint(QPainter::Antialiasing);
		p.setFont(st::semiboldFont->f);
		const auto title = name->getLastText().trimmed();
		const auto padding = st::chatLabelPreviewPadding;
		const auto text = p.fontMetrics().elidedText(
			title.isEmpty() ? tr::lng_marsgram_label_preview(tr::now) : title,
			Qt::ElideRight,
			std::max(0, preview->width() - 2 * padding));
		const auto width = p.fontMetrics().horizontalAdvance(text) + 2 * padding;
		const auto height = st::chatLabelDot;
		const auto rect = QRect((preview->width() - width) / 2,
			(preview->height() - height) / 2, width, height);
		p.setPen(Qt::NoPen);
		p.setBrush(selected->current());
		p.drawRoundedRect(rect, height / 2, height / 2);
		p.setPen(LabelInk(selected->current()));
		p.drawText(rect, Qt::AlignCenter, text);
	}, preview->lifetime());
	auto palette = std::vector<QColor>();
	for (const auto rgb : kLabelPalette) {
		palette.push_back(QColor::fromRgb(rgb));
	}
	AddLabelPalette(box, palette, selected);
	auto recent = std::vector<QColor>();
	for (const auto &entry : session->local().readPref<QByteArray>(kRecentColors).split(',')) {
		const auto tint = QColor(QString::fromLatin1(entry));
		if (tint.isValid() && tint.alpha() == 255 && !ranges::contains(recent, tint)) {
			recent.push_back(tint);
			if (recent.size() == kColumns) {
				break;
			}
		}
	}
	if (!recent.empty()) {
		box->addRow(object_ptr<Ui::FlatLabel>(box, tr::lng_recent_title(), st::boxLabel));
		AddLabelPalette(box, recent, selected);
	}
	const auto custom = box->verticalLayout()->add(object_ptr<Ui::SettingsButton>(
		box, tr::lng_marsgram_label_custom(), st::settingsButtonLightNoIcon));
	custom->setClickedCallback([=] {
		const auto initial = selected->current();
		const auto apply = crl::guard(box, [=](QColor color) {
			color.setAlpha(255);
			*selected = color;
		});
		controller->show(Box([=](not_null<Ui::GenericBox*> picker) {
			picker->setTitle(tr::lng_marsgram_label_custom());
			const auto editor = picker->addRow(object_ptr<ColorEditor>(
				picker, ColorEditor::Mode::HSL, initial));
			const auto accept = [=] {
				apply(editor->color());
				picker->closeBox();
			};
			editor->submitRequests() | rpl::on_next(accept, editor->lifetime());
			picker->setFocusCallback([=] { editor->setInnerFocus(); });
			picker->addButton(tr::lng_settings_save(), accept);
			picker->addButton(tr::lng_cancel(), [=] { picker->closeBox(); });
			picker->setWidth(editor->width());
		}));
	});
	box->addButton(tr::lng_settings_save(), [=] {
		const auto title = name->getLastText().trimmed();
		const auto tint = selected->current();
		if (title.isEmpty()) {
			name->showError();
			return;
		}
		auto updated = Data::ChatLabels(session);
		if (!id) {
			auto next = 1;
			while (ranges::contains(updated, next, &Data::ChatLabel::id)) {
				++next;
			}
			updated.push_back({ next, title, tint });
			if (peer) {
				updated.back().peers.emplace(peer->id);
			}
		} else {
			const auto i = ranges::find(updated, id, &Data::ChatLabel::id);
			if (i == end(updated)) {
				box->closeBox();
				return;
			}
			i->title = title;
			i->color = tint;
		}
		auto saved = QByteArrayList{ tint.name().toLatin1() };
		for (const auto &previous : recent) {
			if (previous.rgb() != tint.rgb() && saved.size() < kColumns) {
				saved.push_back(previous.name().toLatin1());
			}
		}
		session->local().writePref<QByteArray>(kRecentColors, saved.join(','));
		Data::SetChatLabels(session, std::move(updated));
		box->closeBox();
	});
	if (id) {
		box->addLeftButton(tr::lng_theme_delete(), [=] {
			auto updated = Data::ChatLabels(session);
			const auto i = ranges::find(updated, id, &Data::ChatLabel::id);
			if (i != end(updated)) {
				updated.erase(i);
				Data::SetChatLabels(session, std::move(updated));
			}
			box->closeBox();
		});
	}
	box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
}

void SortBox(
		not_null<Ui::GenericBox*> box,
		Session session,
		Data::SmartTab tab) {
	using Sort = Data::SmartSort;
	box->setTitle(rpl::single(Data::SmartTabTitle(tab)));
	const auto index = int(tab);
	const auto draft = box->lifetime().make_state<Data::SmartTabSettings>(
		Data::SmartTabsList(session).at(index));
	const auto container = box->verticalLayout();
	const auto changes = box->lifetime().make_state<rpl::event_stream<>>();
	const auto choose = [=](QString title, Fn<bool()> active, Fn<void()> set) {
		const auto button = container->add(object_ptr<Ui::SettingsButton>(
			container,
			changes->events_starting_with({}) | rpl::map([=] {
				return active() ? u"\u2713  "_q + title : title;
			}),
			st::settingsButtonNoIcon));
		button->setClickedCallback([=] {
			set();
			changes->fire({});
		});
	};
	const auto titles = QStringList{
		tr::lng_marsgram_sort_date(tr::now),
		tr::lng_marsgram_sort_count(tr::now),
		tr::lng_marsgram_members_az(tr::now),
		tr::lng_marsgram_sort_unread(tr::now),
	};
	for (auto i = 0; i != int(Sort::Count); ++i) {
		choose(titles.at(i), [=] { return draft->sort == Sort(i); },
			[=] { draft->sort = Sort(i); });
	}
	choose(tr::lng_marsgram_sort_muted(tr::now),
		[=] { return draft->ignoreMuted; },
		[=] { draft->ignoreMuted = !draft->ignoreMuted; });
	if (tab != Data::SmartTab::All && !Data::ChatLabels(session).empty()) {
		Ui::AddSubsectionTitle(container, tr::lng_marsgram_labels());
		choose(tr::lng_filters_all_short(tr::now),
			[=] { return !draft->label; }, [=] { draft->label = 0; });
		for (const auto &label : Data::ChatLabels(session)) {
			const auto id = label.id;
			choose(label.title, [=] { return draft->label == id; },
				[=] { draft->label = id; });
		}
	}
	box->addButton(tr::lng_settings_apply(), [=] {
		auto list = Data::SmartTabsList(session);
		list[index].sort = draft->sort;
		list[index].ignoreMuted = draft->ignoreMuted;
		list[index].label = draft->label;
		Data::SetSmartTabsList(session, std::move(list));
		box->closeBox();
	});
	box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
}

} // namespace

void ChatLabelsBox(
		not_null<Ui::GenericBox*> box,
		not_null<Window::SessionController*> controller,
		PeerData *peer) {
	const auto session = &controller->session();
	box->setTitle(tr::lng_marsgram_labels());
	const auto container = box->verticalLayout();
	const auto fill = [=] {
		container->clear();
		for (const auto &label : Data::ChatLabels(session)) {
			const auto id = label.id;
			const auto button = container->add(object_ptr<Ui::SettingsButton>(
				container, rpl::single(label.title), st::settingsButtonNoIcon));
			button->setColorOverride(label.color);
			if (!peer) {
				button->setClickedCallback([=] {
					controller->show(Box(EditLabelBox, controller, id, nullptr));
				});
				continue;
			}
			button->toggleOn(rpl::single(label.peers.contains(peer->id)));
			button->toggledChanges() | rpl::on_next([=](bool checked) {
				auto list = Data::ChatLabels(session);
				const auto i = ranges::find(list, id, &Data::ChatLabel::id);
				if (i == end(list)) {
					return;
				}
				if (checked) {
					i->peers.emplace(peer->id);
				} else {
					i->peers.remove(peer->id);
				}
				Data::SetChatLabels(session, std::move(list));
			}, button->lifetime());
		}
		container->add(object_ptr<Ui::SettingsButton>(
			container, tr::lng_marsgram_label_new(), st::settingsButtonLightNoIcon)
		)->setClickedCallback([=] {
			controller->show(Box(EditLabelBox, controller, 0, peer));
		});
	};
	fill();
	Data::SmartTabsChanged(session) | rpl::on_next([=] {
		Ui::PostponeCall(container, fill);
	}, box->lifetime());
	box->addButton(tr::lng_close(), [=] { box->closeBox(); });
}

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
	const auto changes = [=] {
		return rpl::single(rpl::empty) | rpl::then(Data::SmartTabsChanged(session));
	};
	enabled->toggleOn(changes() | rpl::map([=] {
		return Data::SmartTabsEnabled(session);
	}) | rpl::distinct_until_changed());
	enabled->toggledChanges(
	) | rpl::on_next([=](bool toggled) {
		Data::SetSmartTabsEnabled(session, toggled);
	}, enabled->lifetime());

	const auto archive = container->add(object_ptr<Ui::SettingsButton>(
		container,
		tr::lng_smart_tabs_archive(),
		st::settingsButtonNoIcon));
	archive->toggleOn(changes() | rpl::map([=] {
		return Data::SmartTabsIncludeArchive(session);
	}) | rpl::distinct_until_changed());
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
		state->checks.push_back(check);
		check->checkedChanges(
		) | rpl::on_next([=](bool checked) {
			if (state->list[i].enabled == checked) {
				return;
			}
			state->list[i].enabled = checked;
			save();
		}, check->lifetime());
		button->setClickedCallback([=] {
			controller->show(Box(SortBox, session, tab));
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

	Data::SmartTabsChanged(session) | rpl::on_next([=] {
		state->list = Data::SmartTabsList(session);
		for (auto i = 0; i != int(state->list.size()); ++i) {
			state->checks[i]->setChecked(state->list[i].enabled);
			state->icons[i]->update();
		}
	}, box->lifetime());

	Ui::AddSkip(container);
	Ui::AddDividerText(container, tr::lng_marsgram_sort_hint());
	Ui::AddDividerText(container, tr::lng_smart_tabs_about());

	box->addButton(tr::lng_close(), [=] { box->closeBox(); });
}
