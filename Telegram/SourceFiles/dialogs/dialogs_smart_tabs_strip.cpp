/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "dialogs/dialogs_smart_tabs_strip.h"

#include "data/data_chat_filters.h"
#include "data/data_session.h"
#include "data/data_smart_tabs.h"
#include "data/data_unread_value.h"
#include "dialogs/dialogs_main_list.h"
#include "main/main_session.h"
#include "ui/filter_icons.h"
#include "ui/painter.h"
#include "ui/rp_widget.h"
#include "ui/unread_badge_paint.h"
#include "window/window_session_controller.h"
#include "styles/style_dialogs.h"

namespace Dialogs {
namespace {

struct Tab final {
	FilterId id = 0;
	Data::SmartTab tab = {};
	Ui::FilterIcon icon = {};
	int unread = 0;
	bool muted = false;
	bool empty = false;
};

class SmartTabsBar final : public Ui::RpWidget {
public:
	SmartTabsBar(
		QWidget *parent,
		not_null<Window::SessionController*> controller,
		Fn<void(FilterId)> choose,
		Fn<void()> showSettings);

protected:
	void paintEvent(QPaintEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;
	void leaveEventHook(QEvent *e) override;
	void contextMenuEvent(QContextMenuEvent *e) override;

private:
	void scheduleRebuild();
	void rebuild();
	void subscribeToSizes();
	void subscribeToUnread();
	void select(FilterId id);
	void setOver(int index);
	[[nodiscard]] int indexAt(QPoint position) const;
	[[nodiscard]] QRect tabRect(int index) const;
	[[nodiscard]] bool activeShown() const;

	const not_null<Window::SessionController*> _controller;
	const not_null<Main::Session*> _session;
	const Fn<void(FilterId)> _choose;
	const Fn<void()> _showSettings;

	std::vector<Tab> _tabs;
	FilterId _active = 0;
	int _over = -1;
	int _pressed = -1;
	bool _rebuildScheduled = false;
	Ui::UnreadBadgeStyle _badgeSt;

	rpl::lifetime _unreadLifetime;
	rpl::lifetime _sizesLifetime;

};

SmartTabsBar::SmartTabsBar(
	QWidget *parent,
	not_null<Window::SessionController*> controller,
	Fn<void(FilterId)> choose,
	Fn<void()> showSettings)
: RpWidget(parent)
, _controller(controller)
, _session(&controller->session())
, _choose(std::move(choose))
, _showSettings(std::move(showSettings)) {
	_badgeSt.align = style::al_left;
	setMouseTracking(true);

	Data::SmartTabsChanged(
		_session
	) | rpl::on_next([=] {
		subscribeToSizes();
		rebuild();
	}, lifetime());

	_controller->activeChatsFilter(
	) | rpl::on_next([=] {
		update();
	}, lifetime());

	subscribeToSizes();
	rebuild();
}

void SmartTabsBar::scheduleRebuild() {
	if (!_rebuildScheduled) {
		_rebuildScheduled = true;
		crl::on_main(this, [=] { rebuild(); });
	}
}

void SmartTabsBar::subscribeToSizes() {
	_sizesLifetime.destroy();
	const auto filters = &_session->data().chatsFilters();
	for (const auto id : Data::ActiveSmartTabFilterIds(_session)) {
		filters->chatsList(id)->fullSize().changes(
		) | rpl::on_next([=] {
			scheduleRebuild();
		}, _sizesLifetime);
	}
}

void SmartTabsBar::rebuild() {
	_rebuildScheduled = false;
	auto tabs = std::vector<Tab>();
	if (Data::SmartTabsEnabled(_session)) {
		const auto filters = &_session->data().chatsFilters();
		for (const auto &entry : Data::SmartTabsList(_session)) {
			if (!entry.enabled) {
				continue;
			}
			const auto id = Data::SmartTabFilterId(entry.tab);
			tabs.push_back({
				.id = id,
				.tab = entry.tab,
				.icon = entry.icon,
				.empty = id && !filters->chatsList(id)->fullSize().current(),
			});
		}
	}
	const auto same = (tabs.size() == _tabs.size())
		&& ranges::equal(tabs, _tabs, [](const Tab &a, const Tab &b) {
			return (a.id == b.id) && (a.icon == b.icon);
		});
	if (!same) {
		_tabs = std::move(tabs);
		_over = _pressed = -1;
		subscribeToUnread();
	} else {
		for (auto i = 0; i != int(tabs.size()); ++i) {
			_tabs[i].empty = tabs[i].empty;
		}
	}
	if (_active && !ranges::contains(_tabs, _active, &Tab::id)) {
		select(0);
	}
	const auto height = _tabs.empty() ? 0 : st::dialogsSmartTabsHeight;
	if (this->height() != height) {
		resize(width(), height);
	}
	update();
}

void SmartTabsBar::subscribeToUnread() {
	_unreadLifetime.destroy();
	auto includeMuted = Data::IncludeMutedCounterFoldersValue();
	for (auto i = 0; i != int(_tabs.size()); ++i) {
		rpl::combine(
			Data::UnreadStateValue(_session, _tabs[i].id),
			rpl::duplicate(includeMuted)
		) | rpl::on_next([=](
				const Dialogs::UnreadState &unread,
				bool includeMuted) {
			if (i >= int(_tabs.size())) {
				return;
			}
			const auto muted = unread.chatsMuted + unread.marksMuted;
			const auto count = (unread.chats + unread.marks)
				- (includeMuted ? 0 : muted);
			auto &tab = _tabs[i];
			tab.unread = std::max(count, 0);
			tab.muted = includeMuted && (count == muted);
			update(tabRect(i));
		}, _unreadLifetime);
	}
}

void SmartTabsBar::select(FilterId id) {
	_active = id;
	_choose(id);
	update();
}

bool SmartTabsBar::activeShown() const {
	return !_controller->activeChatsFilterCurrent();
}

QRect SmartTabsBar::tabRect(int index) const {
	const auto count = int(_tabs.size());
	if (index < 0 || index >= count) {
		return QRect();
	}
	const auto left = (width() * index) / count;
	const auto right = (width() * (index + 1)) / count;
	return QRect(left, 0, right - left, height());
}

int SmartTabsBar::indexAt(QPoint position) const {
	if (_tabs.empty() || !rect().contains(position)) {
		return -1;
	}
	const auto count = int(_tabs.size());
	const auto index = (position.x() * count) / std::max(width(), 1);
	return std::clamp(index, 0, count - 1);
}

void SmartTabsBar::setOver(int index) {
	if (_over == index) {
		return;
	}
	update(tabRect(_over));
	_over = index;
	update(tabRect(_over));
	setCursor((_over >= 0) ? style::cur_pointer : style::cur_default);
}

void SmartTabsBar::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	p.fillRect(e->rect(), st::dialogsBg);

	const auto activeVisible = activeShown();
	const auto padding = st::dialogsSmartTabsActivePadding;
	const auto radius = st::dialogsSmartTabsActiveRadius;
	for (auto i = 0; i != int(_tabs.size()); ++i) {
		const auto &tab = _tabs[i];
		const auto rect = tabRect(i);
		if (!rect.intersects(e->rect())) {
			continue;
		}
		const auto active = activeVisible && (tab.id == _active);
		if (active || i == _over) {
			auto hq = PainterHighQualityEnabler(p);
			p.setPen(Qt::NoPen);
			p.setBrush(st::dialogsBgOver);
			p.drawRoundedRect(rect.marginsRemoved(padding), radius, radius);
		}
		const auto icon = SmartTabIcon(tab.tab, tab.icon);
		const auto iconLeft = rect.x() + (rect.width() - icon->width()) / 2;
		const auto iconTop = rect.y() + (rect.height() - icon->height()) / 2;
		const auto dimmed = tab.empty && !active;
		if (dimmed) {
			p.setOpacity(st::dialogsSmartTabsEmptyOpacity);
		}
		icon->paint(
			p,
			iconLeft,
			iconTop,
			width(),
			(active ? st::windowActiveTextFg : st::windowSubTextFg)->c);
		if (dimmed) {
			p.setOpacity(1.);
		}
		if (tab.unread > 0) {
			const auto text = (tab.unread > 99)
				? u"99+"_q
				: QString::number(tab.unread);
			auto badge = _badgeSt;
			badge.muted = tab.muted;
			const auto position = st::dialogsSmartTabsBadgePosition;
			Ui::PaintUnreadBadge(
				p,
				text,
				iconLeft + icon->width() + position.x(),
				std::max(iconTop + position.y(), 0),
				badge);
		}
	}
}

void SmartTabsBar::mouseMoveEvent(QMouseEvent *e) {
	setOver(indexAt(e->pos()));
}

void SmartTabsBar::mousePressEvent(QMouseEvent *e) {
	if (e->button() == Qt::LeftButton) {
		_pressed = indexAt(e->pos());
	}
}

void SmartTabsBar::mouseReleaseEvent(QMouseEvent *e) {
	if (e->button() != Qt::LeftButton) {
		return;
	}
	const auto pressed = std::exchange(_pressed, -1);
	const auto index = indexAt(e->pos());
	if (pressed >= 0 && pressed == index && index < int(_tabs.size())) {
		select(_tabs[index].id);
	}
}

void SmartTabsBar::leaveEventHook(QEvent *e) {
	setOver(-1);
}

void SmartTabsBar::contextMenuEvent(QContextMenuEvent *e) {
	e->accept();
	if (_showSettings) {
		_showSettings();
	}
}

} // namespace

not_null<Ui::RpWidget*> AddSmartTabsStrip(
		not_null<Ui::RpWidget*> parent,
		not_null<Window::SessionController*> controller,
		Fn<void(FilterId)> choose,
		Fn<void()> showSettings) {
	return Ui::CreateChild<SmartTabsBar>(
		parent.get(),
		controller,
		std::move(choose),
		std::move(showSettings));
}

not_null<const style::icon*> SmartTabIcon(
		Data::SmartTab tab,
		Ui::FilterIcon chosen) {
	using Tab = Data::SmartTab;
	if (chosen != Data::SmartTabDefaultIcon(tab)) {
		return Ui::LookupFilterIcon(chosen).normal;
	}
	switch (tab) {
	case Tab::All: return &st::dialogsSmartTabIconAll;
	case Tab::Unread: return &st::dialogsSmartTabIconUnread;
	case Tab::Personal: return &st::dialogsSmartTabIconPersonal;
	case Tab::Channels: return &st::dialogsSmartTabIconChannels;
	case Tab::Bots: return &st::dialogsSmartTabIconBots;
	case Tab::PrivateGroups: return &st::dialogsSmartTabIconPrivateGroups;
	case Tab::PublicGroups: return &st::dialogsSmartTabIconPublicGroups;
	case Tab::Groups: return &st::dialogsSmartTabIconGroups;
	case Tab::Admin: return &st::dialogsSmartTabIconAdmin;
	case Tab::Owner: return &st::dialogsSmartTabIconOwner;
	case Tab::Mentions: return &st::dialogsSmartTabIconMentions;
	case Tab::LiveCalls: return &st::dialogsSmartTabIconLiveCalls;
	case Tab::Deleted: return &st::dialogsSmartTabIconDeleted;
	case Tab::kCount: break;
	}
	return Ui::LookupFilterIcon(chosen).normal;
}

} // namespace Dialogs
