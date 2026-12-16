// Run with QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software from a directory
// with 0.h264 through 3.h264 (one 720p IDR per file). No Sunshine hosts needed.
#define SDL_MAIN_HANDLED
#include "SDL_compat.h"
#include "gui/computermodel.h"
#include "gui/appmodel.h"
#include "gui/sdlgamepadkeynavigation.h"
#include "backend/autoupdatechecker.h"
#include "backend/systemproperties.h"
#include "multiview/gridtile.h"
#include "multiview/worker.h"
#include "path.h"
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QQuickStyle>
#include <QTemporaryDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest/QTest>

#ifdef Q_OS_WIN
#include <io.h>
#include <fcntl.h>
#endif

QAtomicInt g_AsyncLoggingEnabled;
using namespace MultiView;

// Exercise the real pipes, decoder and input path with independent processes.
static int fakeWorker()
{
#ifdef Q_OS_WIN
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    char line[16384];
    if (!fgets(line, sizeof(line), stdin)) return 1;
    auto id = QJsonDocument::fromJson(line).object()["uuid"].toString();
    QFile source(id + ".h264"), log(id + ".commands");
    if (!source.open(QFile::ReadOnly) || !log.open(QFile::WriteOnly)) return 2;
    auto data = source.readAll();
    quint32 size = data.size();
    fwrite(&size, sizeof(size), 1, stdout);
    fwrite(data.constData(), size, 1, stdout);
    fflush(stdout);
    Command cmd;
    while (fread(&cmd, sizeof(cmd), 1, stdin) == 1) {
        log.write(reinterpret_cast<const char*>(&cmd), sizeof(cmd));
        log.flush();
    }
    return 0;
}

static void require(bool ok, const char* what)
{
    if (!ok) qFatal("Failed: %s", what);
}

static QQuickItem* findItem(QQuickItem* root, const QString& text)
{
    if (root->isVisible() && root->property("text").toString() == text &&
        root->metaObject()->indexOfSignal("clicked()") >= 0) return root;
    auto label = qvariant_cast<QQuickItem*>(root->property("contentItem"));
    if (label && root->isVisible() && label->property("text").toString() == text &&
        root->metaObject()->indexOfSignal("clicked()") >= 0) return root;
    for (auto child : root->childItems()) {
        if (auto found = findItem(child, text)) return found;
    }
    return nullptr;
}

static void collectTiles(QQuickItem* root, QList<GridTile*>& tiles)
{
    if (auto tile = qobject_cast<GridTile*>(root)) tiles.append(tile);
    for (auto child : root->childItems()) collectTiles(child, tiles);
}

int main(int argc, char** argv)
{
    if (argc == 2 && QByteArray(argv[1]) == "--multiview-worker") return fakeWorker();
    SDL_SetMainReady();
    QGuiApplication app(argc, argv);
    qInstallMessageHandler([](QtMsgType, const QMessageLogContext&, const QString& message) {
        QFile report("smoke-report.txt");
        if (report.open(QFile::WriteOnly | QFile::Append)) report.write(message.toUtf8() + '\n');
    });
    QTemporaryDir tmp;
    require(tmp.isValid(), "temporary directory");
    app.setOrganizationName("MultiviewTest");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, tmp.path());
    Path::initialize(true);
    QSettings settings;
    settings.beginWriteArray("hosts");
    for (int i = 0; i < 4; i++) {
        settings.setArrayIndex(i);
        settings.setValue("uuid", QString::number(i));
        settings.setValue("hostname", QString("PC-0%1").arg(i+1));
    }
    settings.endArray();
    settings.sync();

    qmlRegisterType<GridTile>("MultiView",1,0,"GridTile");
    qmlRegisterType<ComputerModel>("ComputerModel",1,0,"ComputerModel");
    qmlRegisterType<AppModel>("AppModel",1,0,"AppModel");
    qmlRegisterUncreatableType<Session>("Session",1,0,"Session","Session");
    qmlRegisterSingletonType<ComputerManager>("ComputerManager",1,0,"ComputerManager",[](QQmlEngine* e,QJSEngine*)->QObject*{
        auto manager = new ComputerManager(StreamingPreferences::get(e));
        for (auto host : manager->getComputers()) {
            host->state = NvComputer::CS_ONLINE;
            host->pairState = NvComputer::PS_PAIRED;
            host->serverCert = QSslCertificate(IdentityManager::get()->getCertificate());
            host->activeAddress = NvAddress("127.0.0.1", 49000);
            host->activeHttpsPort = 48995;
        }
        return manager;
    });
    qmlRegisterSingletonType<SystemProperties>("SystemProperties",1,0,"SystemProperties",
        [](QQmlEngine*,QJSEngine*)->QObject*{return new SystemProperties();});
    qmlRegisterSingletonType<AutoUpdateChecker>("AutoUpdateChecker",1,0,"AutoUpdateChecker",
        [](QQmlEngine*,QJSEngine*)->QObject*{return new AutoUpdateChecker();});
    qmlRegisterSingletonType<SdlGamepadKeyNavigation>("SdlGamepadKeyNavigation",1,0,"SdlGamepadKeyNavigation",
        [](QQmlEngine* e,QJSEngine*)->QObject*{return new SdlGamepadKeyNavigation(StreamingPreferences::get(e));});
    qmlRegisterSingletonType<StreamingPreferences>("StreamingPreferences",1,0,"StreamingPreferences",
        [](QQmlEngine* e,QJSEngine*)->QObject*{return StreamingPreferences::get(e);});
    QQuickStyle::setStyle("Material");
    qputenv("QT_QUICK_CONTROLS_MATERIAL_VARIANT","Dense");
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("hasMultiView", true);
    engine.rootContext()->setContextProperty("isGuiLaunch", false);
    engine.rootContext()->setContextProperty("initialView", QString("qrc:/gui/PcView.qml"));
    engine.load(QUrl("qrc:/gui/main.qml"));
    require(!engine.rootObjects().isEmpty(), "main window");
    auto window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
    window->resize(1440, 1010);
    window->requestActivate();
    QTest::qWait(400);
    auto button = findItem(window->contentItem(), "2×2 분할 보기");
    require(button && QMetaObject::invokeMethod(button,"clicked"), "open grid");
    QTest::qWait(600);
    QList<GridTile*> tiles;
    collectTiles(window->contentItem(), tiles);
    require(tiles.size() == 4, "four slots");
    auto page = tiles.first()->parentItem();
    while (page && !page->property("multiView").toBool()) page = page->parentItem();
    require(page, "grid page");
    auto assign = [&](int slot, QString id) {
        require(QMetaObject::invokeMethod(page, "assign", Q_ARG(QVariant,slot), Q_ARG(QVariant,id),
            Q_ARG(QVariant,QString("PC-0%1").arg(slot+1))), "assign slot");
    };
    auto press = [&](QString label) {
        auto item = findItem(window->contentItem(), label);
        require(item && item->isEnabled() && QMetaObject::invokeMethod(item, "clicked"), qPrintable(label));
        QTest::qWait(350);
    };
    press("＋  PC 선택");
    press("PC-01   ·   Desktop");
    for (int i=1; i<4; i++) assign(i,QString::number(i));
    for (int n=0; n<250 && !std::all_of(tiles.begin(),tiles.end(),[](auto t){return t->live();}); n++)
        QTest::qWait(50);
    for (auto tile : tiles) require(tile->live(), "decoded picture");
    auto click = [&](int i) {
        auto tile = tiles[i];
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,tile->mapToScene(tile->boundingRect().center()).toPoint());
        QTest::qWait(50);
        require(tile->hasActiveFocus(), "selected slot");
    };
    press("확대");
    require(page->property("expanded").toInt() == 0 && !tiles[1]->isVisible(), "expand");
    press("분할");
    require(tiles[1]->isVisible(), "restore grid");
    click(0);
    QTest::keyPress(window,Qt::Key_A);
    click(1);
    QTest::keyRelease(window,Qt::Key_A);
    click(1);
    QTest::qWait(150);
    require(window->grabWindow().save("multiview.png"), "capture grid");
    QFile first("0.commands"),second("1.commands");
    require(first.open(QFile::ReadOnly) && second.open(QFile::ReadOnly), "input logs");
    auto actions = [](QFile& file) {
        QList<int> result;
        Command cmd;
        while (file.read(reinterpret_cast<char*>(&cmd),sizeof(cmd)) == sizeof(cmd)) {
            if (cmd.type == Command::Move)
                // A half-pixel at the Qt window boundary rounds to one 720p pixel.
                require(qAbs(cmd.a - 640) <= 1 && qAbs(cmd.b - 360) <= 1, "scaled pointer");
            else
                result << cmd.type << cmd.a << cmd.b;
        }
        return result;
    };
    require(actions(first) == QList<int>{Command::Key,65,1, Command::Key,65,0}, "key release on focus loss");
    require(actions(second) == QList<int>{Command::Button,1,1, Command::Button,1,0}, "click only on selected host");
    require(!QFileInfo("2.commands").size() && !QFileInfo("3.commands").size(), "no background input");
    QTest::keyClick(window,Qt::Key_Escape);
    require(!tiles[1]->hasActiveFocus(), "escape");
    assign(2,"");
    assign(2,"1");
    require(!tiles[2]->live() && tiles[0]->live() && tiles[1]->live() && tiles[3]->live(), "isolated stop and duplicate prevention");
    assign(2,"2");
    for (int n=0; n<100 && !tiles[2]->live(); n++) QTest::qWait(50);
    require(tiles[2]->live(), "reconnect");
    for (auto tile : tiles) tile->stop();
    QTest::qWait(200);
    qInfo("PASS: four decoder processes, focus, input, escape, stop, duplicate prevention, reconnect");
    return 0;
}
