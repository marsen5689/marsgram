/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "ui/rp_widget.h"
#include "ui/userpic_view.h"
#include "ui/widgets/tooltip.h"

class PeerData;

namespace Main {
class Session;
} // namespace Main

namespace Dialogs {

class RecentChatsBar final : public Ui::RpWidget, public Ui::AbstractTooltipShower {
public:
	RecentChatsBar(QWidget *parent, not_null<Main::Session*> session);
	~RecentChatsBar() override;

	void pushPeer(not_null<PeerData*> peer);

	[[nodiscard]] bool empty() const {
		return _empty.current();
	}
	[[nodiscard]] rpl::producer<bool> emptyValue() const {
		return _empty.value();
	}
	[[nodiscard]] rpl::producer<not_null<PeerData*>> peerClicked() const {
		return _peerClicked.events();
	}

	// Ui::AbstractTooltipShower interface.
	QString tooltipText() const override;
	QPoint tooltipPos() const override;
	bool tooltipWindowActive() const override;

protected:
	bool eventHook(QEvent *e) override;
	void paintEvent(QPaintEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;
	void leaveEventHook(QEvent *e) override;
	void wheelEvent(QWheelEvent *e) override;
	void resizeEvent(QResizeEvent *e) override;

private:
	struct Item {
		not_null<PeerData*> peer;
		Ui::PeerUserpicView userpicView;
	};

	[[nodiscard]] int itemAt(QPoint pos) const;
	[[nodiscard]] int maxScrollX() const;
	[[nodiscard]] int contentWidth() const;
	void scrollToStart();

	const not_null<Main::Session*> _session;

	std::vector<Item> _items;
	rpl::variable<bool> _empty = true;
	rpl::event_stream<not_null<PeerData*>> _peerClicked;

	int _scrollX = 0;
	int _hoveredIndex = -1;
	int _pressedIndex = -1;
	QPoint _pressPos;
	int _scrollStart = 0;
	bool _dragging = false;

};

} // namespace Dialogs
