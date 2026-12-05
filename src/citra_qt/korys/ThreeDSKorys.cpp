// korys kool konsoles: the 3DS app's own pieces.
#include "ThreeDSKorys.h"

#include <cstring>
#include <QApplication>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QDropEvent>
#include <QMenu>
#include <QMenuBar>
#include <QMimeData>
#include <QTimer>
#include <QUrl>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QUuid>

#include "common/file_util.h"
#include "common/settings.h"
#include "core/hle/service/am/am.h"
#include "core/loader/loader.h"
#include "core/loader/smdh.h"
#ifdef HAVE_SDL2
#include <SDL.h>
#endif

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

// ---- mods ---------------------------------------------------------------------------------------------------

namespace {
const QString kNameFile = QStringLiteral(".korys-mod-name"); // the name of the mod in an active folder

struct Kind {
    QString on;   // load/mods/<id>: what Azahar reads
    QString off;  // load/mods-off/<id>: the switched-off ones, one folder each
};

QString LoadDir() {
    return QString::fromStdString(FileUtil::GetUserPath(FileUtil::UserPath::LoadDir));
}

// Azahar's mod id: updates (0004000E...) use their game's mods
QString ModId(QString id) {
    bool ok = false;
    quint64 v = id.toULongLong(&ok, 16);
    if (ok && (v & 0x000000ff00000000ULL) == 0x0000000e00000000ULL)
        v &= ~0x0000000e00000000ULL;
    return ok ? QStringLiteral("%1").arg(v, 16, 16, QLatin1Char('0')).toUpper() : id.toUpper();
}

Kind ModsOf(const Konsole::Recent& game) {
    const QString id = ModId(game.id);
    return {LoadDir() + QStringLiteral("mods/") + id, LoadDir() + QStringLiteral("mods-off/") + id};
}

Kind TexturesOf(const Konsole::Recent& game) {
    const QString id = ModId(game.id);
    return {LoadDir() + QStringLiteral("textures/") + id,
            LoadDir() + QStringLiteral("textures-off/") + id};
}

bool HasContent(const QString& dir) {
    const QStringList e = QDir(dir).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden);
    for (const QString& n : e)
        if (n != kNameFile && n != QStringLiteral(".DS_Store"))
            return true;
    return false;
}

// the active one's name ("" = none); a folder put there by hand is "Mod added by hand"
QString ActiveName(const Kind& k) {
    if (!HasContent(k.on))
        return {};
    QFile f(k.on + QLatin1Char('/') + kNameFile);
    if (f.open(QIODevice::ReadOnly)) {
        const QString n = QString::fromUtf8(f.readAll()).trimmed();
        if (!n.isEmpty())
            return n;
    }
    return QStringLiteral("Mod added by hand");
}

QStringList OffNames(const Kind& k) {
    return QDir(k.off).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::IgnoreCase);
}

// a folder or file name that is safe on the Mac's disk
QString SafeName(QString n) {
    n.replace(QLatin1Char('/'), QLatin1Char('-')).replace(QLatin1Char(':'), QLatin1Char('-'));
    n = n.trimmed();
    if (n.startsWith(QLatin1Char('.')))
        n.remove(0, 1);
    return n.isEmpty() ? QStringLiteral("Mod") : n.left(100);
}

// switch the active one off: into the off store under its name
bool SwitchOff(const Kind& k) {
    const QString name = ActiveName(k);
    if (name.isEmpty()) {
        QDir(k.on).removeRecursively(); // an empty folder Azahar made
        return true;
    }
    QDir().mkpath(k.off);
    QString to = k.off + QLatin1Char('/') + SafeName(name);
    for (int i = 2; QFileInfo::exists(to); i++)
        to = k.off + QLatin1Char('/') + SafeName(name) + QStringLiteral(" %1").arg(i);
    if (!QDir().rename(k.on, to))
        return false;
    QFile::remove(to + QLatin1Char('/') + kNameFile);
    return true;
}

// one off-store mod becomes the active one
bool SwitchOn(const Kind& k, const QString& name) {
    const QString from = k.off + QLatin1Char('/') + name;
    if (!QFileInfo(from).isDir() || !SwitchOff(k))
        return false;
    QDir().mkpath(QFileInfo(k.on).path());
    if (!QDir().rename(from, k.on))
        return false;
    QFile f(k.on + QLatin1Char('/') + kNameFile);
    if (f.open(QIODevice::WriteOnly))
        f.write(name.toUtf8());
    return true;
}

bool CopyTree(const QString& from, const QString& to) {
    if (QFileInfo(from).isFile())
        return QDir().mkpath(QFileInfo(to).path()) && QFile::copy(from, to);
    if (!QDir().mkpath(to))
        return false;
    QDirIterator it(from, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString src = it.next();
        const QFileInfo fi = it.fileInfo();
        if (fi.fileName() == QStringLiteral(".DS_Store") || src.contains(QStringLiteral("/__MACOSX")))
            continue;
        const QString dst = to + QLatin1Char('/') + QDir(from).relativeFilePath(src);
        if (fi.isDir() ? !QDir().mkpath(dst) : !QFile::copy(src, dst))
            return false;
    }
    return true;
}

const QRegularExpression kTitleId(QStringLiteral("^0004[0-9A-Fa-f]{12}$"));

bool IsLayeredRoot(const QDir& d) {
    for (const char* n : {"romfs", "romfs_ext", "exefs", "code.ips", "code.bps", "exheader.bin"})
        if (QFileInfo::exists(d.filePath(QString::fromLatin1(n))))
            return true;
    return false;
}

// every folder in the tree, shallow first (a mod is a few levels deep at most)
QStringList Folders(const QString& root, int depth = 6) {
    QStringList all{root}, level{root};
    for (int i = 0; i < depth && !level.isEmpty() && all.size() < 4000; i++) {
        QStringList next;
        for (const QString& d : level)
            for (const QString& e :
                 QDir(d).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
                if (e != QStringLiteral("__MACOSX"))
                    next << d + QLatin1Char('/') + e;
        all << next;
        level = next;
    }
    return all;
}

bool HasTextures(const QString& root) {
    QDirIterator it(root, {QStringLiteral("*.png"), QStringLiteral("*.dds"), QStringLiteral("*.ktx")},
                    QDir::Files, QDirIterator::Subdirectories);
    return it.hasNext();
}

QString GameIdIn(const QString& path) {
    QStringList names;
    if (QFileInfo(path).isDir()) {
        for (const QString& d : Folders(path))
            names << QFileInfo(d).fileName();
    } else if (QFileInfo(path).suffix().compare(QStringLiteral("zip"), Qt::CaseInsensitive) == 0) {
        QProcess unzip; // the zip's file list (the Mac's own unzip), without unpacking it
        unzip.start(QStringLiteral("unzip"), {QStringLiteral("-Z1"), path});
        if (unzip.waitForFinished(5000))
            names = QString::fromUtf8(unzip.readAllStandardOutput()).split(QRegularExpression(QStringLiteral("[/\n\r]")));
    }
    for (const QString& n : names)
        if (kTitleId.match(n).hasMatch())
            return ModId(n);
    return {};
}

QString Install(const QString& path, const Konsole::Recent& game, const std::function<void()>& texturesOn) {
    const QFileInfo fi(path);
    QString name = SafeName(fi.isDir() ? fi.fileName() : fi.completeBaseName());
    QString root; // what goes into the game's folder
    bool textures = false;
    QString single; // a lone patch file: code.ips / code.bps

    const QString ext = fi.suffix().toLower();
    if (fi.isFile()) {
        if (ext != QStringLiteral("ips") && ext != QStringLiteral("bps"))
            return QStringLiteral("!“%1” isn't a 3DS mod. Mods are folders (romfs, exefs, code.ips) "
                                  "or texture packs.")
                .arg(fi.fileName());
        root = path;
        single = QStringLiteral("code.") + ext;
    } else {
        const QString id = GameIdIn(path);
        if (!id.isEmpty() && id != ModId(game.id))
            return QStringLiteral("!“%1” is for another game (title id %2), not %3.")
                .arg(fi.fileName(), id, game.name);
        const QStringList folders = Folders(path);
        const QString base = fi.fileName().toLower();
        if (base == QStringLiteral("romfs") || base == QStringLiteral("romfs_ext") ||
            base == QStringLiteral("exefs")) {
            root = path; // the mod's romfs/exefs folder itself
            single = fi.fileName();
        }
        for (const QString& d : folders)
            if (root.isEmpty() && IsLayeredRoot(QDir(d))) {
                root = d;
                break;
            }
        if (root.isEmpty() && HasTextures(path)) {
            textures = true;
            root = path;
            for (const QString& d : folders) // packed as textures/<title id>/ or with its pack.json
                if (kTitleId.match(QFileInfo(d).fileName()).hasMatch() ||
                    QFileInfo::exists(d + QStringLiteral("/pack.json"))) {
                    root = d;
                    break;
                }
        }
        if (root.isEmpty())
            return QStringLiteral("!“%1” doesn't look like a 3DS mod: no romfs, exefs, code.ips or "
                                  "texture pictures in it.")
                .arg(fi.fileName());
        // a mod packed as "<title id>/romfs" or "romfs" alone is named after what was dropped
        // a lone romfs/exefs folder: named after the folder (or unpacked zip) holding only it
        if (!single.isEmpty()) {
            const QDir parent = QFileInfo(path).dir();
            name = parent.entryList(QDir::AllEntries | QDir::NoDotAndDotDot).size() == 1
                       ? SafeName(parent.dirName())
                       : QString();
        }
        if (name.isEmpty() || kTitleId.match(name).hasMatch())
            name = SafeName(game.name + (textures ? QStringLiteral(" textures") : QStringLiteral(" mod")));
    }

    const Kind k = textures ? TexturesOf(game) : ModsOf(game);
    // copy first (a half-copied mod never replaces a working one)
    const QString staging = LoadDir() + QStringLiteral(".korys-staging-") +
                            QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (!CopyTree(root, single.isEmpty() ? staging : staging + QLatin1Char('/') + single)) {
        QDir(staging).removeRecursively();
        return QStringLiteral("!Couldn't copy “%1”. Is the disk full?").arg(fi.fileName());
    }
    // same name: replace that one mod; another one active: switch it off (Azahar runs one at a time)
    QDir(k.off + QLatin1Char('/') + name).removeRecursively();
    QString displaced = ActiveName(k);
    if (displaced == name) {
        QDir(k.on).removeRecursively();
        displaced.clear();
    }
    if (!SwitchOff(k)) {
        QDir(staging).removeRecursively();
        return QStringLiteral("!Couldn't make room for “%1” in the mods folder.").arg(name);
    }
    QDir().mkpath(QFileInfo(k.on).path());
    if (!QDir().rename(staging, k.on)) {
        QDir(staging).removeRecursively();
        return QStringLiteral("!Couldn't put “%1” in the mods folder.").arg(name);
    }
    QFile f(k.on + QLatin1Char('/') + kNameFile);
    if (f.open(QIODevice::WriteOnly))
        f.write(name.toUtf8());
    if (textures && texturesOn)
        QMetaObject::invokeMethod(qApp, texturesOn, Qt::QueuedConnection);

    QString msg = QStringLiteral("Added the %1 “%2” to %3.")
                      .arg(textures ? QStringLiteral("texture pack") : QStringLiteral("mod"), name,
                           game.name);
    if (!displaced.isEmpty())
        msg += QStringLiteral(" “%1” is switched off: the 3DS takes one %2 at a time.")
                   .arg(displaced, textures ? QStringLiteral("texture pack") : QStringLiteral("mod"));
    return msg;
}
} // namespace

Konsole::Mods Mods(std::function<void()> texturesOn) {
    Konsole::Mods m;
    m.kinds = QStringLiteral("mods and texture packs");
    m.fileTypes = {QStringLiteral("ips"), QStringLiteral("bps")};
    m.gameIdOf = [](const QString& path) { return GameIdIn(path); };
    m.install = [texturesOn](const QString& path, const Konsole::Recent& game) {
        return Install(path, game, texturesOn);
    };
    m.list = [](const Konsole::Recent& game) {
        std::vector<Konsole::ModInfo> out;
        for (const Kind& k : {ModsOf(game), TexturesOf(game)}) {
            const QString on = ActiveName(k);
            if (!on.isEmpty())
                out.push_back({on, true});
            for (const QString& n : OffNames(k))
                out.push_back({n, false});
        }
        return out;
    };
    m.setEnabled = [texturesOn](const Konsole::Recent& game, const QString& name, bool on) {
        for (const Kind& k : {ModsOf(game), TexturesOf(game)}) {
            const bool textures = k.on == TexturesOf(game).on;
            if (on && QFileInfo(k.off + QLatin1Char('/') + name).isDir()) {
                SwitchOn(k, name);
                if (textures && texturesOn)
                    texturesOn();
                return;
            }
            if (!on && ActiveName(k) == name) {
                SwitchOff(k);
                return;
            }
        }
    };
    m.folder = [](const Konsole::Recent& game) -> QString {
        for (const Kind& k : {ModsOf(game), TexturesOf(game)}) {
            if (HasContent(k.on))
                return k.on;
            if (QFileInfo(k.off).isDir())
                return k.off;
        }
        return LoadDir() + QStringLiteral("mods");
    };
    return m;
}

void TestHooks(QMenuBar* bar, QWidget* home) {
    const int menus = qEnvironmentVariableIntValue("KONSOLE_TEST_MENUS");
    if (menus > 0 && bar) {
        QTimer::singleShot(menus * 1000, bar, [bar] {
            for (QAction* top : bar->actions()) {
                QMenu* menu = top->menu();
                if (!menu)
                    continue;
                emit menu->aboutToShow();
                Konsole::Log(QStringLiteral("menu %1").arg(Konsole::Quote(menu->title())));
                for (QAction* a : menu->actions())
                    if (!a->isSeparator())
                        Konsole::Log(QStringLiteral("menu   item=%1 keys=%2 enabled=%3")
                                         .arg(Konsole::Quote(a->text()), a->shortcut().toString())
                                         .arg(a->isEnabled() ? 1 : 0));
            }
            int at = 0;
            for (const QString& name : qEnvironmentVariable("KONSOLE_TEST_TRIGGER")
                                           .split(QLatin1Char(','), Qt::SkipEmptyParts))
                QTimer::singleShot(2000 * ++at, bar, [bar, name] {
                    for (QAction* top : bar->actions())
                        if (QMenu* menu = top->menu()) {
                            emit menu->aboutToShow();
                            for (QAction* a : menu->actions())
                                if (a->text() == name) {
                                    Konsole::Log(QStringLiteral("menu click=%1").arg(Konsole::Quote(name)));
                                    a->trigger();
                                    return;
                                }
                        }
                });
        });
    }
    // "<s>:<path>@<x>,<y>"
    for (const QString& item :
         qEnvironmentVariable("KONSOLE_TEST_DROP").split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
        const int colon = item.indexOf(QLatin1Char(':')), at = item.lastIndexOf(QLatin1Char('@'));
        if (colon < 0 || at < colon)
            continue;
        const int s = item.left(colon).toInt();
        const QString path = item.mid(colon + 1, at - colon - 1);
        const QStringList xy = item.mid(at + 1).split(QLatin1Char(','));
        const QPointF pos(xy.value(0).toDouble(), xy.value(1).toDouble());
        QTimer::singleShot(s * 1000, home, [home, path, pos] {
            Konsole::Log(QStringLiteral("test drop=%1").arg(Konsole::Quote(path)));
            QMimeData mime;
            mime.setUrls({QUrl::fromLocalFile(path)});
            // the way a real drag arrives: enter, move, drop (Qt only drops on the widget the drag entered)
            QDragEnterEvent enter(pos.toPoint(), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(home, &enter);
            QDragMoveEvent move(pos.toPoint(), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(home, &move);
            QDropEvent drop(pos, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(home, &drop);
        });
    }
    for (const QString& right : qEnvironmentVariable("KONSOLE_TEST_RIGHTCLICK")
                                    .split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
        const int s = right.section(QLatin1Char('@'), 0, 0).toInt();
        const QStringList xy = right.section(QLatin1Char('@'), 1).split(QLatin1Char(','));
        const QPoint pos(xy.value(0).toInt(), xy.value(1).toInt());
        QTimer::singleShot(s * 1000, home, [home, pos] {
            QContextMenuEvent e(QContextMenuEvent::Mouse, pos, home->mapToGlobal(pos));
            QCoreApplication::sendEvent(home, &e);
        });
    }
    // KONSOLE_TEST_PICK="<s>:<item>;…": click that item in the open right-click menu
    for (const QString& pick :
         qEnvironmentVariable("KONSOLE_TEST_PICK").split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
        const int s = pick.section(QLatin1Char(':'), 0, 0).toInt();
        const QString name = pick.section(QLatin1Char(':'), 1);
        QTimer::singleShot(s * 1000, home, [name] {
            if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget()))
                for (QAction* a : menu->actions())
                    if (a->text() == name) {
                        Konsole::Log(QStringLiteral("test pick=%1").arg(Konsole::Quote(name)));
                        a->trigger();
                        menu->close();
                        return;
                    }
        });
    }
#ifdef HAVE_SDL2
#if SDL_VERSION_ATLEAST(2, 24, 0)
    const int pad = qEnvironmentVariableIntValue("KONSOLE_TEST_PAD");
    if (pad > 0) {
        QTimer::singleShot(4000, home, [home, pad] {
            SDL_VirtualJoystickDesc desc;
            SDL_zero(desc);
            desc.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
            desc.type = SDL_JOYSTICK_TYPE_GAMECONTROLLER;
            desc.naxes = SDL_CONTROLLER_AXIS_MAX;
            desc.nbuttons = SDL_CONTROLLER_BUTTON_MAX;
            desc.name = "Korys Test Pad";
            const int index = SDL_JoystickAttachVirtualEx(&desc);
            if (index < 0)
                return;
            const SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(index);
            QTimer::singleShot(pad * 1000, home, [id] {
                for (int i = 0; i < SDL_NumJoysticks(); i++)
                    if (SDL_JoystickGetDeviceInstanceID(i) == id)
                        SDL_JoystickDetachVirtual(i);
            });
        });
    }
#endif
#endif
}
} // namespace Korys
