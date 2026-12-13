#pragma once

namespace Main {
class Session;
} // namespace Main

namespace Api {

void SendMarsgramBackup(
	not_null<Main::Session*> session,
	const QString &name,
	const QByteArray &content,
	bool automatic,
	Fn<void(bool)> done);

} // namespace Api
