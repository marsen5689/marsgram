#pragma once

namespace Main {
class Session;
} // namespace Main

namespace Core {

inline constexpr auto kMarsgramBackupLimit = 32 * 1024;

void StartMarsgramSettings(not_null<Main::Session*> session);
void MarsgramSettingsChanged(not_null<Main::Session*> session);
[[nodiscard]] rpl::producer<> MarsgramSettingsChanges();
[[nodiscard]] bool MarsgramSettingsShared();
void SetMarsgramSettingsShared(not_null<Main::Session*> session, bool shared);

[[nodiscard]] QString MarsgramBackupName();
[[nodiscard]] QByteArray ExportMarsgramSettings(not_null<Main::Session*> session);
[[nodiscard]] bool ValidMarsgramBackup(const QByteArray &bytes);
void ImportMarsgramSettings(
	not_null<Main::Session*> session,
	const QByteArray &bytes);

[[nodiscard]] bool MarsgramWeeklyBackup(not_null<Main::Session*> session);
void SetMarsgramWeeklyBackup(not_null<Main::Session*> session, bool enabled);
[[nodiscard]] QDateTime MarsgramLastBackup(not_null<Main::Session*> session);
void BackupMarsgramNow(not_null<Main::Session*> session, Fn<void(bool)> done);

} // namespace Core
