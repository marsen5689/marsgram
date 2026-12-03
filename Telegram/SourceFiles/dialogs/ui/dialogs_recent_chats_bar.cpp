/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "dialogs/ui/dialogs_recent_chats_bar.h"

#include "data/components/recent_peers.h"
#include "data/data_peer.h"
#include "main/main_session.h"
#include "ui/painter.h"
#include "styles/style_dialogs.h"
#include "styles/style_widgets.h"

#include <QtWidgets/QApplication>

namespace Dialogs {
namespace {

constexpr auto kBarHeight = 54;
constexpr auto kAvatarSize = 42;
constexpr auto kAvatarTop = (kBarHeight - kAvatarSize) / 2;
constexpr auto kAvatarSpacing = 14;
constexpr auto kSidePadding = 12;
constexpr auto kMaxItems = 20;

} // namespace

RecentChatsBar::RecentChatsBar(
	QWidget *parent,
	not_null<Main::Session*> session)
: RpWidget(parent)
, _session(session) {
	resize(width(), kBarHeight);
	setMouseTracking(true);

	const auto &recent = _session->recentPeers().list();
	for (const auto &peer : ranges::views::reverse(recent)) {
		pushPeer(peer);
	}

	_session->recentPeers().updates(
	) | rpl::on_next([=] {
		for (const auto &peer : ranges::views::reverse(_session->recentPeers().list())) {
			pushPeer(peer);
		}
	}, lifetime());

	_session->downloaderTaskFinished(
	) | rpl::on_next([=] {
		update();
	}, lifetime());
}

RecentChatsBar::~RecentChatsBar() {
	Ui::Tooltip::Hide();
}

void RecentChatsBar::pushPeer(not_null<PeerData*> peer) {
	peer->loadUserpic();

	const auto it = ranges::find(_items, peer, &Item::peer);
	if (it != _items.end()) {
		auto item = std::move(*it);
		_items.erase(it);
		_items.insert(_items.begin(), std::move(item));
	} else {
		if (int(_items.size()) >= kMaxItems) {
			_items.pop_back();
		}
		_items.insert(_items.begin(), { peer, {} });
	}

	_empty = _items.empty();
	scrollToStart();
	update();
}

int RecentChatsBar::contentWidth() const {
	if (_items.empty()) {
		return 0;
	}
	return kSidePadding * 2
		+ int(_items.size()) * (kAvatarSize + kAvatarSpacing)
		- kAvatarSpacing;
}

int RecentChatsBar::maxScrollX() const {
	return std::max(0, contentWidth() - width());
}

void RecentChatsBar::scrollToStart() {
	_scrollX = 0;
}

int RecentChatsBar::itemAt(QPoint pos) const {
	if (pos.y() < kAvatarTop || pos.y() > kAvatarTop + kAvatarSize) {
		return -1;
	}
	const auto radius = kAvatarSize / 2;
	const auto cy = kAvatarTop + radius;
	for (auto i = 0; i != int(_items.size()); ++i) {
		const auto rawX = kSidePadding + i * (kAvatarSize + kAvatarSpacing) - _scrollX;
		const auto x = rtl() ? (width() - rawX - kAvatarSize) : rawX;
		const auto cx = x + radius;
		const auto dx = pos.x() - cx;
		const auto dy = pos.y() - cy;
		if (dx * dx + dy * dy <= radius * radius) {
			return i;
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

	for (auto i = 0; i != int(_items.size()); ++i) {
		const auto rawX = kSidePadding + i * (kAvatarSize + kAvatarSpacing) - _scrollX;
		const auto x = rtl() ? (width() - rawX - kAvatarSize) : rawX;
		if (x + kAvatarSize < 0 || x > width()) {
			continue;
		}
		const auto y = kAvatarTop;
		auto &item = _items[i];
		item.peer->paintUserpicLeft(p, item.userpicView, rawX, y, width(), kAvatarSize);

		if (i == _hoveredIndex) {
			auto hq = PainterHighQualityEnabler(p);
			p.setPen(QPen(st::dialogsBgActive, 2));
			p.setBrush(Qt::NoBrush);
			p.drawEllipse(QRectF(x - 1, y - 1, kAvatarSize + 2, kAvatarSize + 2));
		}
	}
}

QString RecentChatsBar::tooltipText() const {
	if (_hoveredIndex >= 0 && _hoveredIndex < int(_items.size())) {
		return _items[_hoveredIndex].peer->name();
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

} // namespace Dialogs
