#pragma once

class QJsonObject;

namespace Main {
class Session;
} // namespace Main

namespace Data {

enum class MarsgramLayout {
	Message,
	Chat,
	Header,
	MainMenu,
	Private,
	Groups,
	Channels,
	Bots,
	Topics,
	Count,
};

struct MarsgramOrder {
	QStringList keys;
	QStringList hidden;

	[[nodiscard]] bool shown(const QString &key) const {
		return !hidden.contains(key);
	}
	friend bool operator==(const MarsgramOrder &, const MarsgramOrder &) = default;
};

[[nodiscard]] MarsgramOrder DefaultMarsgramOrder(MarsgramLayout layout);
[[nodiscard]] MarsgramOrder MarsgramOrderFor(
	not_null<Main::Session*> session,
	MarsgramLayout layout);
void SetMarsgramOrder(
	not_null<Main::Session*> session,
	MarsgramLayout layout,
	const MarsgramOrder &order);
[[nodiscard]] rpl::producer<> MarsgramLayoutChanges(
	not_null<Main::Session*> session);
[[nodiscard]] QJsonObject MarsgramLayouts(not_null<Main::Session*> session);
[[nodiscard]] bool ValidMarsgramLayouts(const QJsonObject &data);
void ApplyMarsgramLayouts(
	not_null<Main::Session*> session,
	const QJsonObject &data);

} // namespace Data
