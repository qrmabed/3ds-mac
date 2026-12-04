// korys kool konsoles: the 3DS app's own pieces.
#include "ThreeDSKorys.h"

#include <cstring>
#include <QFileInfo>

#include "common/settings.h"
#include "core/hle/service/am/am.h"
#include "core/loader/loader.h"
#include "core/loader/smdh.h"

namespace Korys {
namespace {
QImage IconFrom(const Loader::SMDH& smdh) {
    const std::vector<u16> icon = smdh.GetIcon(true);
    return QImage(reinterpret_cast<const uchar*>(icon.data()), 48, 48, QImage::Format_RGB16)
        .copy()
        .scaled(192, 192, Qt::IgnoreAspectRatio, Qt::FastTransformation);
}

QString TitleFrom(const Loader::SMDH& smdh) {
    const auto t = smdh.GetShortTitle(Loader::SMDH::TitleLanguage::English);
    return QString::fromUtf16(t.data()).trimmed();
}
} // namespace

Konsole::GameInfo Read3DS(const QString& path) {
    Konsole::GameInfo info;
    const QString file = QFileInfo(path).fileName();
    if (QFileInfo(path).suffix().toLower() == QStringLiteral("cia"))
        return info; // installed first, then started: see GMainWindow::KorysInstall

    // what's inside the file, not its name: a damaged or renamed file stops here, not mid-launch
    auto loader = Loader::IdentifyFile(path.toStdString()) == Loader::FileType::Unknown
                      ? nullptr
                      : Loader::GetLoader(path.toStdString());
    if (!loader) {
        info.error = QStringLiteral("“%1” isn't a 3DS game, or it's damaged.").arg(file);
        return info;
    }
    u64 id = 0;
    const Loader::ResultStatus r = loader->ReadProgramId(id);
    if (r == Loader::ResultStatus::ErrorEncrypted) {
        info.error = QStringLiteral("“%1” is encrypted. The 3DS app plays decrypted games "
                                    "(the kind a 3DS dumping tool makes).")
                         .arg(file);
        return info;
    }
    std::vector<u8> smdh_data;
    if (loader->ReadIcon(smdh_data, true) == Loader::ResultStatus::Success &&
        Loader::IsValidSMDH(smdh_data)) {
        Loader::SMDH smdh;
        std::memcpy(&smdh, smdh_data.data(), sizeof(Loader::SMDH));
        info.name = TitleFrom(smdh);
        info.art = IconFrom(smdh);
    }
    if (info.name.isEmpty()) {
        std::string title;
        if (loader->ReadTitle(title, true) == Loader::ResultStatus::Success)
            info.name = QString::fromStdString(title);
    }
    if (info.name.isEmpty())
        info.name = QFileInfo(path).completeBaseName();
    info.id = QStringLiteral("%1").arg(id, 16, 16, QLatin1Char('0')).toUpper();
    info.ok = true;
    return info;
}

quint64 CIAApplicationId(const QString& path) {
    auto infos = Service::AM::GetCIAInfos(path.toStdString());
    if (infos.Failed())
        return 0;
    const u64 tid = infos.Unwrap().first.tid;
    return (tid >> 32) == 0x00040000 ? tid : 0; // 0004 0000 = an application (a game)
}

QString Summary() {
    return QStringLiteral("scale=%1x renderer=%2 shaders=%3 vsync=%4 cpuclock=%5")
        .arg(Settings::values.resolution_factor.GetValue())
        .arg(Settings::values.graphics_api.GetValue() == Settings::GraphicsAPI::Vulkan
                 ? QStringLiteral("Vulkan")
                 : Settings::values.graphics_api.GetValue() == Settings::GraphicsAPI::OpenGL
                       ? QStringLiteral("OpenGL")
                       : QStringLiteral("Software"))
        .arg(Settings::values.async_shader_compilation.GetValue() ? QStringLiteral("async")
                                                                    : QStringLiteral("sync"))
        .arg(Settings::values.use_vsync.GetValue() ? 1 : 0)
        .arg(Settings::values.cpu_clock_percentage.GetValue());
}
} // namespace Korys
