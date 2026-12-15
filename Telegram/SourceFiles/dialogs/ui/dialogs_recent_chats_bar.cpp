/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "dialogs/ui/dialogs_recent_chats_bar.h"

#include "data/components/recent_peers.h"
#include "core/application.h"
#include "data/data_user.h"
#include "history/view/history_view_foreign_chat.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "data/data_changes.h"
#include "data/data_marsgram.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_smart_tabs.h"
#include "storage/storage_account.h"
#include "base/timer.h"
#include "dialogs/dialogs_common.h"
#include "history/history.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "settings/sections/settings_marsgram.h"
#include "ui/boxes/confirm_box.h"
#include "ui/qt_object_factory.h"
#include "ui/widgets/popup_menu.h"
#include "ui/painter.h"
#include "window/window_session_controller.h"
#include "styles/style_dialogs.h"
#include "styles/style_dialogs_layout.h"
#include "styles/style_menu_icons.h"
#include "styles/style_widgets.h"

#include <QtWidgets/QApplication>
#include <algorithm>
#include <array>

namespace Dialogs {
namespace {

constexpr auto kMaxItems = 100;
constexpr auto kMaxHidden = 100;
constexpr auto kMaxCounter = 99;

using Metrics = RecentChatsBar::Metrics;

[[nodiscard]] bool ValidPeerId(PeerId peerId) {
	return peerIsUser(peerId)
		|| peerIsChat(peerId)
		|| peerIsChannel(peerId);
}

// All the sizes in the style are given for the default userpic size,
// for another one everything is scaled together with the userpic.
[[nodiscard]] Metrics ComputeMetrics(int size) {
	const auto photo = style::ConvertScale(size);
	const auto ratio = photo / float64(st::recentChatsPhotoSize);
	const auto scaled = [&](int value) {
		return std::max(int(base::SafeRound(value * ratio)), 1);
	};
	const auto &font = st::recentChatsBadgeFont;
	return {
		.height = scaled(st::recentChatsBarHeight),
		.photo = photo,
		.skip = scaled(st::recentChatsPhotoSkip),
		.padding = scaled(st::recentChatsPadding),
		.badge = scaled(st::recentChatsBadgeHeight),
		.badgePadding = scaled(st::recentChatsBadgePadding),
		.badgeShift = scaled(st::recentChatsBadgeShift),
		.badgeIcon = scaled(st::recentChatsBadgeIconSize),
		.mark = scaled(st::recentChatsUnreadMarkSize),
		.pin = scaled(st::recentChatsPinSize),
		.pinIcon = scaled(st::recentChatsPinIconSize),
		.font = style::font(
			scaled(font->size()),
			font->flags(),
			font->family()),
	};
}

[[nodiscard]] BadgesState ComputeBadges(not_null<PeerData*> peer) {
	if (const auto history = peer->owner().historyLoaded(peer)) {
		return history->chatListBadgesState();
	}
	return {};
}

[[nodiscard]] QString CounterText(int count) {
	return (count > kMaxCounter)
		? (QString::number(kMaxCounter) + '+')
		: QString::number(count);
}

// A rounded badge with an outline of the bar background, so it stays
// readable over any userpic.
void PaintBadgeBg(QPainter &p, QRect rect, const style::color &bg) {
	const auto outline = st::recentChatsBadgeOutline;
	const auto outer = rect.marginsAdded(
		{ outline, outline, outline, outline });
	const auto radius = rect.height() / 2.;
	p.setPen(Qt::NoPen);
	p.setBrush(st::dialogsBg);
	p.drawRoundedRect(outer, radius + outline, radius + outline);
	p.setBrush(bg);
	p.drawRoundedRect(rect, radius, radius);
}

void PaintBadgeIcon(
		QPainter &p,
		QRect rect,
		const style::icon &icon,
		int size) {
	const auto scale = size / float64(std::max(icon.width(), 1));
	p.save();
	p.translate(
		rect.x() + (rect.width() - size) / 2.,
		rect.y() + (rect.height() - size) / 2.);
	p.scale(scale, scale);
	icon.paint(p, 0, 0, icon.width());
	p.restore();
}

// Bottom right: unread counter (or the unread mark), bottom left: pin,
// top right: unread mention, top left: unread reaction.
//
// The badges of one row share the width of the userpic with the shifts,
// keeping at least the outline width between them. A wide counter takes
// its place first: the pin beside it becomes smaller and it is skipped
// when even the smallest one doesn't fit, so the badges never overlap.
void PaintBadges(
		QPainter &p,
		const Metrics &m,
		BadgesState badges,
		bool pinned,
		int x,
		int y) {
	if (badges.empty() && !pinned) {
		return;
	}
	auto hq = PainterHighQualityEnabler(p);
	const auto gap = st::recentChatsBadgeOutline;
	const auto height = m.badge;
	const auto left = x - m.badgeShift;
	const auto right = x + m.photo + m.badgeShift;
	const auto top = y - m.badgeShift;
	const auto bottom = y + m.photo + m.badgeShift;
	const auto full = right - left;
	const auto unreadBg = [&] {
		return badges.unreadMuted
			? st::dialogsUnreadBgMuted
			: st::dialogsUnreadBg;
	};
	auto pin = pinned ? m.pin : 0;
	if (badges.unread && badges.unreadCounter > 0) {
		const auto text = CounterText(badges.unreadCounter);
		const auto textWidth = m.font->width(text);
		const auto narrow = std::max(textWidth + 2 * gap, height);
		if (pin > 0) {
			pin = std::min(pin, full - gap - narrow);
			if (pin < m.badgeIcon) {
				pin = 0;
			}
		}
		const auto available = (pin > 0) ? (full - gap - pin) : full;
		const auto width = std::min(
			std::max(textWidth + 2 * m.badgePadding, height),
			available);
		const auto rect = QRect(right - width, bottom - height, width, height);
		PaintBadgeBg(p, rect, unreadBg());
		p.setFont(m.font);
		p.setPen(st::dialogsUnreadFg);
		p.drawText(rect, text, style::al_center);
	} else if (badges.unread) {
		const auto rect = QRect(
			right - height + (height - m.mark) / 2,
			bottom - height + (height - m.mark) / 2,
			m.mark,
			m.mark);
		PaintBadgeBg(p, rect, unreadBg());
	}
	if (pin > 0) {
		const auto rect = QRect(left, bottom - pin, pin, pin);
		PaintBadgeBg(p, rect, st::dialogsBg);
		PaintBadgeIcon(
			p,
			rect,
			st::dialogsPinnedIcon.icon,
			(m.pinIcon * pin) / m.pin);
	}
	if (badges.mention) {
		const auto rect = QRect(right - height, top, height, height);
		PaintBadgeBg(
			p,
			rect,
			badges.mentionMuted ? st::dialogsUnreadBgMuted : st::dialogsUnreadBg);
		PaintBadgeIcon(
			p,
			rect,
			st::dialogsUnreadMentionBadge.icon,
			m.badgeIcon);
	}
	const auto bothFit = (2 * height + gap <= full);
	if (badges.reaction && (bothFit || !badges.mention)) {
		const auto rect = QRect(left, top, height, height);
		PaintBadgeBg(
			p,
			rect,
			badges.reactionMuted ? st::dialogsUnreadBgMuted : st::dialogsDraftFg);
		PaintBadgeIcon(
			p,
			rect,
			st::dialogsUnreadReactionBadge.icon,
			m.badgeIcon);
	}
}

} // namespace

RecentChatsBar::RecentChatsBar(
	QWidget *parent,
	not_null<Window::SessionController*> controller,
	bool favorites)
: RpWidget(parent)
, _controller(controller)
, _session(&controller->session())
, _favorites(favorites)
, _pinned(favorites ? std::vector<PeerId>() : Data::RecentChatsPinned(_session))
, _hidden(Data::RecentChatsHidden(_session)) {
	setMouseTracking(true);

	Data::RecentChatsPhotoSizeValue(
		_session
	) | rpl::on_next([=](int size) {
		applyPhotoSize(size);
	}, lifetime());

	auto cleanPinned = std::vector<PeerId>();
	cleanPinned.reserve(_pinned.size());
	for (const auto &peerId : _pinned) {
		if (!ValidPeerId(peerId) || ranges::contains(cleanPinned, peerId)) {
			continue;
		}
		cleanPinned.push_back(peerId);
		const auto peer = _session->data().peer(peerId);
		peer->loadUserpic();
		_items.push_back({ peer, {} });
	}
	_pinned = std::move(cleanPinned);

	using Feature = Data::MarsgramFeature;
	Data::MarsgramFeatureValue(
		_session,
		_favorites ? Feature::FavoritesBar : Feature::RecentChatsBar
	) | rpl::on_next([=](bool enabled) {
		_enabled = enabled;
		refreshEmpty();
	}, lifetime());

	Data::MarsgramFeatureValue(
		_session,
		Feature::RecentChatsBadges
	) | rpl::on_next([=](bool enabled) {
		_badges = enabled;
		update();
	}, lifetime());

	Data::MarsgramFeatureValue(_session, Feature::RecentNames
	) | rpl::on_next([=](bool names) {
		_names = names;
		applyPhotoSize(Data::RecentChatsPhotoSize(_session));
	}, lifetime());
	Data::FavoriteChatsChanged(_session) | rpl::on_next([=] {
		itemsChanged();
	}, lifetime());
	if (_favorites) {
		Data::MarsgramFeatureValue(_session, Feature::ForeignFavorites
		) | rpl::on_next([=] { watchFavorites(); }, lifetime());
		Core::App().domain().accountsChanges() | rpl::on_next([=] {
			watchFavorites();
		}, lifetime());
	}
	Data::RecentLimitValue(_session) | rpl::on_next([=] {
		itemsChanged();
	}, lifetime());
	Data::MarsgramFeatureValue(_session, Feature::RecentExcludeFavorites
	) | rpl::on_next([=] {
		itemsChanged();
	}, lifetime());
	const auto appendUnpinned = [&](not_null<PeerData*> peer) {
		if (int(_items.size()) - int(_pinned.size()) >= kMaxItems
			|| hasPeer(peer)
			|| ranges::contains(_hidden, peer->id)) {
			return;
		}
		peer->loadUserpic();
		_items.push_back({ peer, {} });
	};
	if (!_favorites && Data::MarsgramFeatureEnabled(
			_session, Feature::RecentRemember)) {
		if (const auto saved = Data::RecentChatsHistory(_session)) {
			for (const auto &peerId : *saved) {
				if (ValidPeerId(peerId)) {
					appendUnpinned(_session->data().peer(peerId));
				}
			}
		} else {
			for (const auto &peer : _session->recentPeers().list()) {
				appendUnpinned(peer);
			}
		}
	}
	itemsChanged();

	if (!_favorites) {
		Data::RecentChatPushed(_session) | rpl::on_next([=](not_null<PeerData*> peer) {
			pushPeer(peer);
		}, lifetime());
		Data::MarsgramFeatureValue(_session, Feature::RecentRemember
		) | rpl::on_next([=] {
			saveHistory();
		}, lifetime());
	}

	_session->downloaderTaskFinished(
	) | rpl::on_next([=] {
		update();
	}, lifetime());

	using HistoryFlag = Data::HistoryUpdate::Flag;
	_session->changes().historyUpdates(
		HistoryFlag::UnreadView
		| HistoryFlag::UnreadMentions
		| HistoryFlag::UnreadReactions
	) | rpl::filter([=](const Data::HistoryUpdate &update) {
		return hasPeer(update.history->peer);
	}) | rpl::on_next([=] {
		update();
	}, lifetime());

	using PeerFlag = Data::PeerUpdate::Flag;
	_session->changes().peerUpdates(
		PeerFlag::Notifications
		| PeerFlag::Photo
		| PeerFlag::Name
	) | rpl::filter([=](const Data::PeerUpdate &update) {
		return hasPeer(update.peer);
	}) | rpl::on_next([=](const Data::PeerUpdate &update) {
		if (update.flags & PeerFlag::Photo) {
			update.peer->loadUserpic();
		}
		this->update();
	}, lifetime());
}

bool RecentChatsBar::hasPeer(not_null<PeerData*> peer) const {
	return ranges::contains(_items, peer, &Item::peer);
}

bool RecentChatsBar::isPinned(not_null<PeerData*> peer) const {
	return ranges::contains(_pinned, peer->id);
}

void RecentChatsBar::refreshEmpty() {
	_empty = !_enabled || _visible.empty();
}

void RecentChatsBar::watchFavorites() {
	_accountsLifetime.destroy();
	if (Data::MarsgramFeatureEnabled(_session, Data::MarsgramFeature::ForeignFavorites)) {
		for (const auto &[index, account] : Core::App().domain().accounts()) {
			if (account.get() != &_session->account()) {
				account->sessionChanges() | rpl::on_next([=] {
					_menu = nullptr;
					itemsChanged();
				}, _accountsLifetime);
			}
		}
	}
	itemsChanged();
}

void RecentChatsBar::rebuildVisible() {
	const auto favorites = Data::FavoriteChats(_session);
	if (_favorites) {
		_sourcesLifetime.destroy();
		_items.clear();
		for (const auto id : favorites) {
			if (ValidPeerId(id)) {
				const auto peer = _session->data().peer(id);
				peer->loadUserpic();
				_items.push_back({ peer, {} });
			}
		}
		if (Data::MarsgramFeatureEnabled(_session, Data::MarsgramFeature::ForeignFavorites)) {
			for (const auto &[index, account] : Core::App().domain().accounts()) {
				const auto source = account->maybeSession();
				if (!source || source == _session) {
					continue;
				}
				for (const auto id : Data::FavoriteChats(source)) {
					if (ValidPeerId(id)) {
						const auto peer = source->data().peer(id);
						peer->loadUserpic();
						_items.push_back({ peer, {} });
					}
				}
				Data::FavoriteChatsChanged(source) | rpl::on_next([=] {
					itemsChanged();
				}, _sourcesLifetime);
				source->downloaderTaskFinished() | rpl::on_next([=] {
					update();
				}, _sourcesLifetime);
				source->changes().historyUpdates(Data::HistoryUpdate::Flag::UnreadView
				) | rpl::on_next([=] { update(); }, _sourcesLifetime);
			}
		}
	}
	const auto exclude = !_favorites && Data::MarsgramFeatureEnabled(
		_session, Data::MarsgramFeature::RecentExcludeFavorites);
	auto left = Data::RecentLimit(_session);
	_visible.clear();
	for (auto i = 0; i < int(_items.size()); ++i) {
		if (exclude && ranges::contains(favorites, _items[i].peer->id)) {
			continue;
		}
		if (!_favorites && i >= int(_pinned.size())) {
			if (left == 0) {
				break;
			}
			--left;
		}
		_visible.push_back(i);
	}
}

void RecentChatsBar::applyPhotoSize(int size) {
	_metrics = ComputeMetrics(size);
	resize(width(), _metrics.height + (_names ? _metrics.font->height : 0));
	_scrollX = std::clamp(_scrollX, 0, maxScrollX());
	update();
}

int RecentChatsBar::photoTop() const {
	return (_metrics.height - _metrics.photo) / 2;
}

int RecentChatsBar::itemLeft(int index) const {
	return _metrics.padding + index * (_metrics.photo + _metrics.skip);
}

RecentChatsBar::~RecentChatsBar() {
	Ui::Tooltip::Hide();
}

void RecentChatsBar::pushPeer(not_null<PeerData*> peer) {
	if (_favorites) {
		return;
	}
	const auto i = ranges::find(_hidden, peer->id);
	if (i != end(_hidden)) {
		_hidden.erase(i);
		Data::SetRecentChatsHidden(_session, _hidden);
	}
	addPeer(peer);
}

// Pinned chats always occupy the start of the bar in the order they were
// pinned, the rest follow sorted by the last use. Chats removed from the
// bar stay hidden until they are opened again.
void RecentChatsBar::addPeer(not_null<PeerData*> peer) {
	if (ranges::contains(_hidden, peer->id)) {
		return;
	}
	peer->loadUserpic();

	if (!isPinned(peer)) {
		const auto pinned = int(_pinned.size());
		const auto i = ranges::find(_items, peer, &Item::peer);
		if (i == end(_items) || (i != begin(_items) + pinned)) {
			auto item = Item{ peer, {} };
			if (i != end(_items)) {
				item = std::move(*i);
				_items.erase(i);
			} else if (int(_items.size()) - pinned >= kMaxItems) {
				_items.pop_back();
			}
			_items.insert(begin(_items) + pinned, std::move(item));
			saveHistory();
		}
	}

	rebuildVisible();
	refreshEmpty();
	scrollToStart();
	update();
}

void RecentChatsBar::togglePinned(not_null<PeerData*> peer) {
	const auto i = ranges::find(_items, peer, &Item::peer);
	if (i == end(_items)) {
		return;
	}
	auto item = std::move(*i);
	_items.erase(i);
	const auto j = ranges::find(_pinned, peer->id);
	const auto pin = (j == end(_pinned));
	if (pin) {
		_pinned.push_back(peer->id);
	} else {
		_pinned.erase(j);
	}
	const auto position = int(_pinned.size()) - (pin ? 1 : 0);
	_items.insert(begin(_items) + position, std::move(item));
	while (int(_items.size()) - int(_pinned.size()) > kMaxItems) {
		_items.pop_back();
	}
	Data::SetRecentChatsPinned(_session, _pinned);
	saveHistory();
	itemsChanged();
}

void RecentChatsBar::removePeer(not_null<PeerData*> peer) {
	const auto i = ranges::find(_items, peer, &Item::peer);
	if (i != end(_items)) {
		_items.erase(i);
	}
	const auto j = ranges::find(_pinned, peer->id);
	if (j != end(_pinned)) {
		_pinned.erase(j);
		Data::SetRecentChatsPinned(_session, _pinned);
	}
	hidePeer(peer->id);
	Data::SetRecentChatsHidden(_session, _hidden);
	saveHistory();
	itemsChanged();
}

void RecentChatsBar::clearUnpinned() {
	for (const auto &peer : _session->recentPeers().list()) {
		if (!isPinned(peer)) {
			hidePeer(peer->id);
		}
	}
	const auto from = begin(_items) + int(_pinned.size());
	for (auto i = from; i != end(_items); ++i) {
		hidePeer(i->peer->id);
	}
	_items.erase(from, end(_items));
	Data::SetRecentChatsHidden(_session, _hidden);
	saveHistory();
	itemsChanged();
}

void RecentChatsBar::hidePeer(PeerId peerId) {
	if (ranges::contains(_hidden, peerId)) {
		return;
	}
	_hidden.push_back(peerId);
	if (int(_hidden.size()) > kMaxHidden) {
		_hidden.erase(begin(_hidden));
	}
}

void RecentChatsBar::saveHistory() const {
	if (!Data::MarsgramFeatureEnabled(_session, Data::MarsgramFeature::RecentRemember)) {
		Data::SetRecentChatsHistory(_session, {});
		return;
	}
	auto history = std::vector<PeerId>();
	const auto pinned = int(_pinned.size());
	const auto count = std::min(int(_items.size()) - pinned, kMaxItems);
	if (count > 0) {
		history.reserve(count);
		for (auto i = 0; i != count; ++i) {
			history.push_back(_items[pinned + i].peer->id);
		}
	}
	Data::SetRecentChatsHistory(_session, history);
}

void RecentChatsBar::itemsChanged() {
	rebuildVisible();
	_hoveredIndex = _pressedIndex = -1;
	setCursor(style::cur_default);
	Ui::Tooltip::Hide();
	_scrollX = std::clamp(_scrollX, 0, maxScrollX());
	refreshEmpty();
	_itemsUpdates.fire({});
	update();
}

int RecentChatsBar::contentWidth() const {
	if (_visible.empty()) {
		return 0;
	}
	return _metrics.padding * 2
		+ int(_visible.size()) * (_metrics.photo + _metrics.skip)
		- _metrics.skip;
}

int RecentChatsBar::maxScrollX() const {
	return std::max(0, contentWidth() - width());
}

void RecentChatsBar::scrollToStart() {
	_scrollX = 0;
}

int RecentChatsBar::itemAt(QPoint pos) const {
	const auto size = _metrics.photo;
	const auto photoTop = this->photoTop();
	if (pos.y() < photoTop || pos.y() > photoTop + size) {
		return -1;
	}
	const auto radius = size / 2;
	const auto cy = photoTop + radius;
	for (auto i = 0; i != int(_visible.size()); ++i) {
		const auto rawX = itemLeft(i) - _scrollX;
		const auto x = rtl() ? (width() - rawX - size) : rawX;
		const auto cx = x + radius;
		const auto dx = pos.x() - cx;
		const auto dy = pos.y() - cy;
		if (dx * dx + dy * dy <= radius * radius) {
			return _visible[i];
		}
	}
	return -1;
}

void RecentChatsBar::paintEvent(QPaintEvent *e) {
	Painter p(this);

	p.fillRect(rect(), st::dialogsBg);
	p.fillRect(0, height() - st::lineWidth, width(), st::lineWidth, st::shadowFg);

	if (_items.empty()) {
		return;
	}

	const auto size = _metrics.photo;
	const auto reach = _metrics.badgeShift
		+ st::recentChatsBadgeOutline
		+ _metrics.padding;
	for (auto i = 0; i != int(_visible.size()); ++i) {
		const auto rawX = itemLeft(i) - _scrollX;
		const auto x = rtl() ? (width() - rawX - size) : rawX;
		if (x + size + reach < 0 || x - reach > width()) {
			continue;
		}
		const auto y = photoTop();
		auto &item = _items[_visible[i]];
		item.peer->paintUserpicLeft(p, item.userpicView, rawX, y, width(), size);
		if (_favorites) {
			p.save();
			p.setRenderHint(QPainter::Antialiasing);
			p.setPen(QPen(st::dialogsBg->c, st::lineWidth));
			auto left = x;
			for (const auto &label : Data::ChatLabels(&item.peer->session())) {
				if (label.peers.contains(item.peer->id)) {
					const auto d = _metrics.badgeIcon;
					p.setBrush(label.color);
					p.drawEllipse(QRect(left, y, d, d));
					left += d;
					if (left + d > x + size) break;
				}
			}
			p.restore();
			if (&item.peer->session() != _session) {
				const auto d = _metrics.badge;
				item.peer->session().user()->paintUserpicLeft(
					p, item.accountView, rawX, y + size - d, width(), d);
			}
		}
		if (_names) {
			p.setFont(_metrics.font);
			p.setPen(st::windowFg);
			p.drawText(
				QRect(x, y + size, size, _metrics.font->height),
				style::al_center,
				_metrics.font->elided(item.peer->name(), size));
		}

		PaintBadges(
			p,
			_metrics,
			_badges ? ComputeBadges(item.peer) : BadgesState(),
			isPinned(item.peer),
			x,
			y);
	}
}

QString RecentChatsBar::tooltipText() const {
	if (_hoveredIndex >= 0 && _hoveredIndex < int(_items.size())) {
		const auto peer = _items[_hoveredIndex].peer;
		return _favorites
			? peer->name() + u" · "_q + peer->session().user()->name()
			: peer->name();
	}
	return {};
}

QPoint RecentChatsBar::tooltipPos() const {
	return QCursor::pos();
}

bool RecentChatsBar::tooltipWindowActive() const {
	return window()->isActiveWindow();
}

void RecentChatsBar::mousePressEvent(QMouseEvent *e) {
	if (e->button() == Qt::LeftButton) {
		_pressPos = e->pos();
		_scrollStart = _scrollX;
		_dragging = false;
		_pressedIndex = itemAt(e->pos());
	}
}

void RecentChatsBar::mouseMoveEvent(QMouseEvent *e) {
	if (e->buttons() & Qt::LeftButton) {
		if (!_dragging && (_pressPos - e->pos()).manhattanLength() > QApplication::startDragDistance()) {
			_dragging = true;
			Ui::Tooltip::Hide();
		}
		if (_dragging) {
			if (_favorites && _pressedIndex >= 0) {
				const auto target = itemAt(e->pos());
				if (target >= 0 && target != _pressedIndex
					&& &_items[target].peer->session() == &_items[_pressedIndex].peer->session()) {
					auto item = std::move(_items[_pressedIndex]);
					_items.erase(begin(_items) + _pressedIndex);
					_items.insert(begin(_items) + target, std::move(item));
					_pressedIndex = target;
					update();
				}
				return;
			}
			const auto dx = e->pos().x() - _pressPos.x();
			_scrollX = std::clamp(_scrollStart - (rtl() ? -dx : dx), 0, maxScrollX());
			update();
			return;
		}
	}
	const auto hovered = itemAt(e->pos());
	if (hovered != _hoveredIndex) {
		_hoveredIndex = hovered;
		setCursor(_hoveredIndex >= 0 ? style::cur_pointer : style::cur_default);
		if (_hoveredIndex >= 0) {
			Ui::Tooltip::Show(0, this);
		} else {
			Ui::Tooltip::Hide();
		}
		update();
	}
}

void RecentChatsBar::mouseReleaseEvent(QMouseEvent *e) {
	if (e->button() == Qt::LeftButton) {
		if (_favorites && _dragging && _pressedIndex >= 0) {
			const auto source = &_items[_pressedIndex].peer->session();
			auto ids = std::vector<PeerId>();
			for (const auto &item : _items) {
				if (&item.peer->session() == source) {
					ids.push_back(item.peer->id);
				}
			}
			Data::SetFavoriteChats(source, std::move(ids));
		}
		if (!_dragging && _pressedIndex >= 0 && _pressedIndex == itemAt(e->pos())) {
			const auto peer = _items[_pressedIndex].peer;
			_peerClicked.fire_copy(peer);
		}
		_dragging = false;
		_pressedIndex = -1;
		update();
	}
}

void RecentChatsBar::leaveEventHook(QEvent *e) {
	if (_hoveredIndex >= 0) {
		_hoveredIndex = -1;
		setCursor(style::cur_default);
		Ui::Tooltip::Hide();
		update();
	}
}

bool RecentChatsBar::eventHook(QEvent *e) {
	if (e->type() == QEvent::Wheel) {
		wheelEvent(static_cast<QWheelEvent*>(e));
		return true;
	}
	return RpWidget::eventHook(e);
}

void RecentChatsBar::wheelEvent(QWheelEvent *e) {
	e->accept();

	auto delta = e->pixelDelta().x();
	if (delta == 0) {
		delta = e->pixelDelta().y();
	}
	if (delta == 0) {
		delta = e->angleDelta().x();
		if (delta == 0) {
			delta = e->angleDelta().y();
		}
	}
	if (delta != 0) {
		const auto max = maxScrollX();
		if (max > 0) {
			_scrollX = std::clamp(_scrollX - (rtl() ? -delta : delta), 0, max);
			update();
		}
	}
}

void RecentChatsBar::resizeEvent(QResizeEvent *e) {
	_scrollX = std::clamp(_scrollX, 0, maxScrollX());
}

void RecentChatsBar::contextMenuEvent(QContextMenuEvent *e) {
	_menu = nullptr;
	const auto index = itemAt(e->pos());
	if (index < 0) {
		return;
	}
	Ui::Tooltip::Hide();
	const auto peer = _items[index].peer;
	const auto pinned = isPinned(peer);
	const auto controller = _controller;
	const auto session = _session;
	const auto weak = base::make_weak(this);
	_menu = base::make_unique_q<Ui::PopupMenu>(
		this,
		st::popupMenuWithIcons);
	if (&peer->session() == session && controller->isPrimary()
		&& Data::MarsgramFeatureEnabled(
			session,
			Data::MarsgramFeature::MultiChat)
		&& (!peer->isForum()
			|| peer->useSubsectionTabs()
			|| peer->viewForumAsMessages())) {
		_menu->addAction(
			tr::lng_marsgram_open_split(tr::now),
			[=] {
				controller->openInSplitPane(peer->owner().history(peer));
			},
			&st::menuIconNewWindow);
	}
	const auto favorite = ranges::contains(Data::FavoriteChats(&peer->session()), peer->id);
	_menu->addAction(
		favorite ? tr::lng_faved_stickers_remove(tr::now) : tr::lng_faved_stickers_add(tr::now),
		[=] { Data::ToggleFavoriteChat(peer); },
		favorite ? &st::menuIconUnfave : &st::menuIconFave);
	if (_favorites) {
		_menu->popup(e->globalPos());
		e->accept();
		return;
	}
	_menu->addAction(
		(pinned
			? tr::lng_context_unpin_from_top(tr::now)
			: tr::lng_context_pin_to_top(tr::now)),
		crl::guard(this, [=] { togglePinned(peer); }),
		pinned ? &st::menuIconUnpin : &st::menuIconPin);
	_menu->addAction(
		tr::lng_recent_remove(tr::now),
		crl::guard(this, [=] { removePeer(peer); }),
		&st::menuIconDelete);
	_menu->addAction(tr::lng_profile_clear_history(tr::now), [=] {
		controller->show(Ui::MakeConfirmBox({
			.text = tr::lng_marsgram_recent_clear_sure(tr::now),
			.confirmed = [=](Fn<void()> close) {
				if (const auto strong = weak.get()) {
					strong->clearUnpinned();
				}
				close();
			},
			.confirmText = tr::lng_recent_clear(tr::now),
		}));
	}, &st::menuIconClear);
	_menu->addAction(tr::lng_menu_settings(tr::now), [=] {
		controller->showSettings(Settings::MarsgramId());
	}, &st::menuIconSettings);
	_menu->addSeparator();
	_menu->addAction(tr::lng_marsgram_recent_disable(tr::now), [=] {
		Data::SetMarsgramFeatureEnabled(
			session,
			Data::MarsgramFeature::RecentChatsBar,
			false);
	}, &st::menuIconCancel);
	_menu->popup(e->globalPos());
	e->accept();
}

namespace {

class FavoritesDock final : public Ui::RpWidget {
public:
	FavoritesDock(
		not_null<Ui::RpWidget*> parent,
		not_null<Window::SessionController*> controller)
	: RpWidget(parent)
	, _controller(controller)
	, _bar(Ui::CreateChild<RecentChatsBar>(this, controller, true))
	, _hide([=] {
		if (!underMouse() && !QApplication::activePopupWidget()) {
			_open = false;
			layoutDock();
		} else if (!underMouse()) {
			_hide.callOnce(300);
		}
	}) {
		const auto session = &controller->session();
		const auto saved = session->local().readPref<int>("marsgram_dock", 1500);
		_edge = std::clamp(saved / 1000, 0, 3);
		_fraction = std::clamp(saved % 1000, 0, 999);
		setCursor(Qt::SizeAllCursor);
		setAccessibleName(tr::lng_marsgram_favorites(tr::now));
		_bar->peerClicked() | rpl::on_next([=](not_null<PeerData*> peer) {
			_open = false;
			layoutDock();
			if (&peer->session() != session) {
				HistoryView::ShowForeignChat(controller, peer->owner().history(peer));
			} else if ((QApplication::keyboardModifiers() & Qt::ShiftModifier)
				&& Data::MarsgramFeatureEnabled(session, Data::MarsgramFeature::MultiChat)) {
				controller->openInSplitPane(peer->owner().history(peer));
			} else {
				controller->showPeerHistory(peer, Window::SectionShow::Way::ClearStack);
			}
		}, lifetime());
		parent->sizeValue() | rpl::on_next([=] { layoutDock(); }, lifetime());
		_bar->heightValue() | rpl::on_next([=] { layoutDock(); }, lifetime());
		_bar->emptyValue() | rpl::on_next([=](bool empty) {
			if (empty) _open = false;
			layoutDock();
			setVisible(!empty);
		}, lifetime());
		_bar->itemsUpdates() | rpl::on_next([=] {
			layoutDock();
		}, lifetime());
		Data::SmartTabsChanged(session) | rpl::on_next([=] {
			_bar->update();
		}, lifetime());
	}

private:
	void layoutDock() {
		const auto w = parentWidget()->width();
		const auto h = parentWidget()->height();
		const auto side = _edge < 2;
		const auto thin = st::favoritesDockWidth;
		const auto longSide = st::favoritesDockLength;
		const auto extent = side ? h : w;
		const auto offset = std::max(0, extent - longSide) * _fraction / 999;
		auto handle = side
			? QRect(_edge ? w - thin : 0, offset, thin, longSide)
			: QRect(offset, _edge == 2 ? 0 : h - thin, longSide, thin);
		const auto bw = std::min(_bar->preferredWidth(), std::max(0, w - (side ? thin : 0)));
		const auto bh = _bar->height();
		const auto panel = QRect(
			side ? (_edge ? w - thin - bw : thin)
				: std::clamp(handle.center().x() - bw / 2, 0, w - bw),
			side ? std::clamp(handle.center().y() - bh / 2, 0, std::max(0, h - bh))
				: (_edge == 2 ? thin : h - thin - bh),
			bw, bh);
		const auto bounds = _open ? handle.united(panel) : handle;
		_handle = handle.translated(-bounds.topLeft());
		setGeometry(bounds);
		_bar->setGeometry(panel.translated(-bounds.topLeft()));
		_bar->setVisible(_open);
		auto mask = QRegion(_handle);
		if (_open) mask += _bar->geometry();
		setMask(mask);
		update();
	}
	void enterEventHook(QEnterEvent*) override {
		_hide.cancel();
		if (!_drag) {
			_open = true;
			layoutDock();
		}
	}
	void leaveEventHook(QEvent*) override {
		_hide.callOnce(300);
	}
	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() == Qt::LeftButton) {
			_start = e->globalPos();
			_drag = true;
		}
	}
	void mouseMoveEvent(QMouseEvent *e) override {
		if (!_drag || (e->globalPos() - _start).manhattanLength()
				< QApplication::startDragDistance()) return;
		_open = false;
		const auto p = parentWidget()->mapFromGlobal(e->globalPos());
		const auto w = parentWidget()->width();
		const auto h = parentWidget()->height();
		const auto distances = std::array{ p.x(), w - p.x(), p.y(), h - p.y() };
		_edge = int(std::min_element(begin(distances), end(distances)) - begin(distances));
		const auto span = std::max(1, (_edge < 2 ? h : w) - st::favoritesDockLength);
		const auto pos = (_edge < 2 ? p.y() : p.x()) - st::favoritesDockLength / 2;
		_fraction = std::clamp(pos, 0, span) * 999 / span;
		layoutDock();
	}
	void mouseReleaseEvent(QMouseEvent*) override {
		if (!_drag) return;
		_drag = false;
		_controller->session().local().writePref<int>(
			"marsgram_dock", _edge * 1000 + _fraction);
	}
	void paintEvent(QPaintEvent*) override {
		auto p = QPainter(this);
		p.setRenderHint(QPainter::Antialiasing);
		p.fillRect(_handle, st::windowActiveTextFg->c);
		p.translate(_handle.center());
		p.rotate(_edge == 0 ? 0 : _edge == 1 ? 180 : _edge == 2 ? 90 : -90);
		const auto d = st::favoritesDockArrow;
		p.setPen(QPen(st::windowBg->c, st::lineWidth * 2));
		p.drawLine(-d / 2, -d, d / 2, 0);
		p.drawLine(d / 2, 0, -d / 2, d);
	}
	const not_null<Window::SessionController*> _controller;
	RecentChatsBar *_bar = nullptr;
	base::Timer _hide;
	QPoint _start;
	QRect _handle;
	int _edge = 1;
	int _fraction = 500;
	bool _drag = false;
	bool _open = false;
};

} // namespace

Ui::RpWidget *CreateFavoritesDock(
		not_null<Ui::RpWidget*> parent,
		not_null<Window::SessionController*> controller) {
	return Ui::CreateChild<FavoritesDock>(parent, controller);
}

} // namespace Dialogs
