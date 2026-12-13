#include "data/data_marsgram_layout.h"

#include "core/marsgram_settings.h"
#include "main/main_session.h"
#include "storage/storage_account.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>

namespace Data {
namespace {

using Layout = MarsgramLayout;
constexpr auto kPref = "marsgram_layouts"_cs;
constexpr auto kNames = std::array{
	"message", "chat", "header", "main", "private", "groups",
	"channels", "bots", "topics",
};
static_assert(kNames.size() == int(Layout::Count));

[[nodiscard]] QString Name(Layout layout) {
	return QString::fromLatin1(kNames[int(layout)]);
}

[[nodiscard]] std::optional<MarsgramOrder> Decode(
		Layout layout,
		const QJsonValue &value) {
	auto order = DefaultMarsgramOrder(layout);
	if (value.isUndefined()) {
		return order;
	}
	if (!value.isArray()) {
		return std::nullopt;
	}
	auto remaining = order.keys;
	order.keys.clear();
	order.hidden.clear();
	for (const auto &entry : value.toArray()) {
		auto key = entry.toString();
		if (key.startsWith('-')) {
			key.remove(0, 1);
			order.hidden.push_back(key);
		}
		if (!remaining.removeOne(key)) {
			return std::nullopt;
		}
		order.keys.push_back(key);
	}
	if (!remaining.isEmpty()) {
		return std::nullopt;
	}
	return order;
}

struct LayoutState {
	QJsonObject data;
	rpl::event_stream<> changes;
};

[[nodiscard]] LayoutState &Lookup(not_null<Main::Session*> session) {
	static auto states = base::flat_map<Main::Session*, LayoutState*>();
	const auto key = session.get();
	if (const auto i = states.find(key); i != end(states)) {
		return *i->second;
	}
	const auto state = session->lifetime().make_state<LayoutState>();
	const auto stored = QJsonDocument::fromJson(
		session->local().readPref<QByteArray>(kPref)).object();
	if (ValidMarsgramLayouts(stored)) {
		state->data = stored;
	}
	states.emplace(key, state);
	session->lifetime().add([=] { states.remove(key); });
	return *state;
}

} // namespace

MarsgramOrder DefaultMarsgramOrder(Layout layout) {
	switch (layout) {
	case Layout::Message:
		return { u"reply edit pin copy translate ai link forward delete report select"_q.split(' ') };
	case Layout::Chat:
		return { u"window archive pin info mute unread receipt folder account block clear delete leave"_q.split(' ') };
	case Layout::Header:
		return { u"search call video group split info"_q.split(' '), { u"video"_q, u"split"_q } };
	case Layout::MainMenu:
		return { u"update profile bots group channel contacts calls saved wallet news marsgram"_q.split(' '), { u"marsgram"_q } };
	case Layout::Private:
	case Layout::Groups:
	case Layout::Channels:
	case Layout::Bots:
	case Layout::Topics:
		return { u"admins members recent stats bot photos videos files music links voice gifs"_q.split(' ') };
	case Layout::Count: break;
	}
	Unexpected("Layout in DefaultMarsgramOrder.");
}

MarsgramOrder MarsgramOrderFor(
		not_null<Main::Session*> session,
		Layout layout) {
	const auto order = Decode(layout, Lookup(session).data.value(Name(layout)));
	return order ? *order : DefaultMarsgramOrder(layout);
}

void SetMarsgramOrder(
		not_null<Main::Session*> session,
		Layout layout,
		const MarsgramOrder &order) {
	auto data = MarsgramLayouts(session);
	if (order == DefaultMarsgramOrder(layout)) {
		data.remove(Name(layout));
	} else {
		auto array = QJsonArray();
		for (const auto &key : order.keys) {
			array.append(order.shown(key) ? key : u"-"_q + key);
		}
		data.insert(Name(layout), array);
	}
	ApplyMarsgramLayouts(session, data);
	Core::MarsgramSettingsChanged(session);
}

rpl::producer<> MarsgramLayoutChanges(not_null<Main::Session*> session) {
	return Lookup(session).changes.events();
}

QJsonObject MarsgramLayouts(not_null<Main::Session*> session) {
	return Lookup(session).data;
}

bool ValidMarsgramLayouts(const QJsonObject &data) {
	auto remaining = data;
	for (auto i = 0; i != int(Layout::Count); ++i) {
		const auto layout = Layout(i);
		const auto name = Name(layout);
		if (remaining.contains(name) && !Decode(layout, remaining.take(name))) {
			return false;
		}
	}
	return remaining.isEmpty();
}

void ApplyMarsgramLayouts(
		not_null<Main::Session*> session,
		const QJsonObject &data) {
	auto &state = Lookup(session);
	if (state.data == data) {
		return;
	}
	state.data = data;
	session->local().writePref<QByteArray>(
		kPref,
		QJsonDocument(data).toJson(QJsonDocument::Compact));
	state.changes.fire({});
}

} // namespace Data
