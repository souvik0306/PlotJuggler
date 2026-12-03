#include "mainwindow.h"
#include "transforms/lua_custom_function.h"
#include "color_map.h"
#include <QApplication>
#include <QDebug>
#include <QFileDialog>
#include <QMessageBox>
#include <QProgressDialog>
#include <QProcess>
#include <QSettings>
#include <QTimer>
#include <QStandardPaths>
#include <QDataStream>
#include <cmath>
#include <unistd.h>

#define CHECK(condition) do { if (!(condition)) { qCritical() << "FAIL" << #condition << "line" << __LINE__; return 2; } } while (false)

QByteArray bytes(const QString& path)
{
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return {};
  return file.readAll();
}

struct FakeStreamer : PJ::DataStreamer
{
  int calls = 0;
  const char* name() const override { return "Session test live source"; }
  bool start(QStringList*) override { ++calls; return true; }
  void shutdown() override {}
  bool isRunning() const override { return false; }
  bool xmlLoadState(const QDomElement&) override { ++calls; return true; }
  bool xmlSaveState(QDomDocument&, QDomElement& elem) const override {
    elem.setAttribute("credential", "do-not-persist"); return true;
  }
};
struct FakePublisher : PJ::StatePublisher
{
  int calls = 0;
  const char* name() const override { return "Session test publisher"; }
  bool enabled() const override { return false; }
  void updateState(double) override {}
  void play(double) override {}
  void setEnabled(bool) override { ++calls; }
  bool xmlLoadState(const QDomElement&) override { ++calls; return true; }
  bool xmlSaveState(QDomDocument&, QDomElement& elem) const override {
    elem.setAttribute("credential", "do-not-persist"); return true;
  }
};

int main(int argc, char** argv)
{
  QApplication app(argc, argv);
  app.setOrganizationName("PlotJuggler");
  app.setApplicationName("PlotJuggler-3");
  QSettings::setDefaultFormat(QSettings::IniFormat);
  const QString mode = argc > 1 ? argv[1] : "verify";
  QSettings settings;
  settings.setValue("Preferences::use_opengl", false);
  settings.setValue("MainWindow.restoreLastSession", mode != "disabled");
  settings.setValue("MainWindow.autoSaveIntervalSeconds", 5);
  const QString root = qEnvironmentVariable("PJ_SESSION_TEST_ROOT", QDir::currentPath());
  const QString session = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + "/session/last_session.xml";
  const auto before = bytes(session);
  QCommandLineParser parser;
  for (const auto& name : {"enabled_plugins", "disabled_plugins", "skin_path", "window_title", "buffer_size", "datafile", "layout", "plugin_folders", "start_streamer"})
    parser.addOption(QCommandLineOption(name, name, "value"));
  for (const auto& name : {"test", "publish", "start-empty", "clear-session"})
    parser.addOption(QCommandLineOption(name));
  QStringList args{"driver", "--enabled_plugins", "libDataLoadULog;libDataLoadROS;libDataLoadCSV;libParserROS1",
      "--plugin_folders", qEnvironmentVariable("PJ_SESSION_TEST_PLUGINS",
          root + "/build-3.9-baseline/devel/lib/plotjuggler;" + root + "/build-ros/devel/lib/plotjuggler_ros")};
  if (mode == "explicit" || mode == "explicit-layout")
    args << "--layout" << root + "/evidence/manual-baseline.xml";
  if (mode == "explicit-data") args << "--datafile" << root + "/fixtures/sample.ulg";
  if (mode == "start-empty") args << "--start-empty";
  if (mode == "clear") args << "--clear-session";
  parser.process(args);
  // Automatically acknowledge warnings, and fail if a topic/loader selection
  // dialog is shown during a supposedly unattended restore.
  bool unexpected_dialog = false;
  QTimer watchdog;
  QObject::connect(&watchdog, &QTimer::timeout, [&]() {
    if (auto modal = qobject_cast<QDialog*>(app.activeModalWidget())) {
      if (qobject_cast<QProgressDialog*>(modal)) return;
      if (auto warning = qobject_cast<QMessageBox*>(modal)) warning->accept();
      else { qWarning() << "Unexpected dialog" << modal->metaObject()->className() << modal->windowTitle(); unexpected_dialog = true; modal->reject(); }
    }
  });
  watchdog.start(20);
  MainWindow window(parser);
  window.resize(760, 540);
  window.show();
  app.processEvents();
  CHECK(!unexpected_dialog);

  if (mode == "seed" || mode == "crash" || mode == "periodic") {
    CHECK(window._data_loader.count("DataLoad ROS bags"));
    PJ::FileLoadInfo bag;
    bag.filename = root + "/fixtures/session.bag";
    bag.prefix = "bag";
    CHECK(bag.plugin_config.setContent(QString("<plugin ID='DataLoad ROS bags'><selected_topics value='/session/value'/><max_array_size value='100'/></plugin>")));
    auto bag_names = window.loadDataFromFile(bag);
    CHECK(!bag_names.empty());
    std::string source;
    for (auto& name : bag_names) {
      if (window._mapped_plot_data.numeric.count(name) &&
          window._mapped_plot_data.numeric.at(name).size() == 3) { source = name; break; }
    }
    CHECK(!source.empty());
    CHECK(source.find("ignored") == std::string::npos);
    PJ::FileLoadInfo ulog;
    ulog.filename = root + "/fixtures/sample.ulg";
    ulog.prefix = "ulog";
    auto ulog_names = window.loadDataFromFile(ulog);
    CHECK(ulog_names.size() == 778);
    SnippetData snippet;
    snippet.alias_name = "twice";
    snippet.linked_source = QString::fromStdString(source);
    snippet.function = "return value * 2";
    auto custom = std::make_shared<LuaCustomFunction>(snippet);
    custom->calculateAndAdd(window._mapped_plot_data);
    window._transform_functions["twice"] = custom;
    window._curvelist_widget->addCustom("twice");
    auto colormap = std::make_shared<ColorMap>();
    CHECK(colormap->setScrip("return '#336699'").valid());
    ColorMapLibrary()["Session color"] = colormap;
    auto first = window._main_tabbed_widget->currentTab();
    CHECK(first->plotAt(0)->addCurve(source, QColor("#dc2222")));
    auto dock = qobject_cast<DockWidget*>(first->dockArea(0)->currentDockWidget());
    CHECK(dock);
    auto split = dock->splitHorizontal();
    CHECK(split->plotWidget()->addCurve("twice", QColor("#2255dd")));
    auto second = window._main_tabbed_widget->addTab("IMU");
    std::string ulog_source;
    for (auto& name : ulog_names) if (window._mapped_plot_data.numeric.at(name).size() > 10) { ulog_source = name; break; }
    CHECK(!ulog_source.empty());
    CHECK(second->plotAt(0)->addCurve(ulog_source, QColor("#22bb55")));
    window._main_tabbed_widget->tabWidget()->setCurrentIndex(1);
    window.updateTimeOffset();
    window.ui->buttonLink->setChecked(false);
    window.linkedZoomOut();
    first->plotAt(0)->setZoomRectangle(QRectF(0.25, -10, 1.25, 20), false);
    window.onTimeSlider_valueChanged(101.5);
    window.ui->mainSplitter->setSizes({220, 520});
    app.processEvents();
    if (mode == "periodic") {
      QEventLoop loop;
      QTimer::singleShot(5500, &loop, &QEventLoop::quit);
      loop.exec();
      CHECK(QFile::exists(session));
    } else if (mode == "crash") {
      CHECK(window.saveLastSession());
      qInfo() << "PASS committed snapshot before forced termination";
      ::_exit(0);
    }
    window.grab().save(root + "/evidence/session-before.png");
    window.close();
    CHECK(QFile::exists(session));
    QFile::remove(root + "/evidence/session-before.xml");
    CHECK(QFile::copy(session, root + "/evidence/session-before.xml"));
    qInfo() << "PASS" << mode << "ROS and ULog, topics, prefixes, two tabs, split panes, Lua, zoom and tracker";
    return 0;
  }
  if (mode == "reload") {
    CHECK(window.ui->buttonReloadData->isEnabled());
    window.on_buttonReloadData_clicked();
    CHECK(!unexpected_dialog);
    CHECK(window._loaded_datafiles_previous.size() == 2);
    CHECK(window.ui->buttonReloadData->isEnabled());
    CHECK(window._mapped_plot_data.numeric.size() > 778);
    CHECK(window._mapped_plot_data.numeric.at("twice").at(2).y == 6);
    qInfo() << "PASS reload restored files without a selection dialog";
    return 0;
  }
  if (mode == "verify") {
    CHECK(window._session_saving_allowed);
    CHECK(window._loaded_datafiles_history.size() == 2);
    CHECK(window._loaded_datafiles_previous.size() == 2);
    CHECK(window.ui->buttonReloadData->isEnabled());
    const auto recent = QSettings().value("MainWindow.recentlyLoadedDatafile").toStringList();
    CHECK(recent.contains(root + "/fixtures/session.bag"));
    CHECK(recent.contains(root + "/fixtures/sample.ulg"));
    CHECK(window._mapped_plot_data.numeric.count("twice"));
    const auto& derived = window._mapped_plot_data.numeric.at("twice");
    CHECK(derived.size() == 3);
    CHECK(derived.at(0).y == 2 && derived.at(2).y == 6);
    CHECK(ColorMapLibrary().count("Session color"));
    CHECK(ColorMapLibrary().at("Session color")->mapColor(1) == QColor("#336699"));
    CHECK(window._main_tabbed_widget->tabWidget()->count() == 2);
    CHECK(window._main_tabbed_widget->tabWidget()->currentIndex() == 1);
    auto first = static_cast<PlotDocker*>(window._main_tabbed_widget->tabWidget()->widget(0));
    CHECK(first->plotCount() == 2);
    CHECK(std::abs(window._tracker_time - 101.5) < 0.000001);
    QDomDocument expected;
    CHECK(expected.setContent(before));
    QDataStream saved_splitter(QByteArray::fromBase64(expected.documentElement()
        .firstChildElement("session").attribute("splitter").toLatin1()));
    qint32 magic, version;
    QList<int> expected_sizes;
    saved_splitter >> magic >> version >> expected_sizes;
    const auto actual_sizes = window.ui->mainSplitter->sizes();
    CHECK(expected_sizes.size() == 2 && actual_sizes.size() == 2);
    const double expected_ratio = double(expected_sizes[0]) / (expected_sizes[0] + expected_sizes[1]);
    const double actual_ratio = double(actual_sizes[0]) / (actual_sizes[0] + actual_sizes[1]);
    CHECK(std::abs(expected_ratio - actual_ratio) < 0.02);
    auto actual = window.xmlSaveState();
    auto expected_ranges = expected.elementsByTagName("range");
    auto actual_ranges = actual.elementsByTagName("range");
    CHECK(expected_ranges.size() == actual_ranges.size());
    for (int i = 0; i < expected_ranges.size(); i++)
      for (const auto& attr : {"left", "right", "bottom", "top"})
        CHECK(std::abs(expected_ranges.at(i).toElement().attribute(attr).toDouble() -
                       actual_ranges.at(i).toElement().attribute(attr).toDouble()) < 0.00001);
    auto expected_curves = expected.elementsByTagName("curve");
    auto actual_curves = actual.elementsByTagName("curve");
    CHECK(expected_curves.size() == actual_curves.size());
    for (int i = 0; i < expected_curves.size(); i++) {
      CHECK(expected_curves.at(i).toElement().attribute("name") == actual_curves.at(i).toElement().attribute("name"));
      CHECK(expected_curves.at(i).toElement().attribute("color") == actual_curves.at(i).toElement().attribute("color"));
    }
    // Restored files must expose samples for signals that were never plotted.
    std::string unplotted;
    for (const auto& entry : window._mapped_plot_data.numeric) {
      bool plotted = false;
      for (int i = 0; i < actual_curves.size(); ++i)
        plotted |= actual_curves.at(i).toElement().attribute("name").toStdString() == entry.first;
      if (!plotted && entry.second.size() > 10) { unplotted = entry.first; break; }
    }
    CHECK(!unplotted.empty());
    auto dock = qobject_cast<DockWidget*>(first->dockArea(0)->currentDockWidget());
    CHECK(dock->plotWidget()->addCurve(unplotted));
    dock->plotWidget()->removeCurve(QString::fromStdString(unplotted));
    CHECK(!window._active_streamer_plugin);
    for (const auto& publisher : window._state_publisher) CHECK(!publisher.second->enabled());
    window.grab().save(root + "/evidence/session-after.png");
    window.close();
    QFile::remove(root + "/evidence/session-after.xml");
    CHECK(QFile::copy(session, root + "/evidence/session-after.xml"));
  } else if (mode == "manual-flags") {
    for (bool data : {false, true}) for (bool scripts : {false, true}) {
      auto doc = window.layoutDocument(root + "/evidence", data, scripts);
      const auto element = doc.documentElement();
      CHECK(!element.firstChildElement("previouslyLoaded_Datafiles").isNull() == data);
      CHECK(!element.firstChildElement("customMathEquations").isNull() == scripts);
      CHECK(!element.firstChildElement("colorMaps").isNull() == scripts);
      const auto path = root + QString("/evidence/manual-%1-%2.xml").arg(data).arg(scripts);
      QFile file(path);
      CHECK(file.open(QIODevice::WriteOnly));
      CHECK(file.write(doc.toByteArray()) > 0);
      file.close();
      CHECK(window.loadLayoutFromFile(path));
      CHECK(window._mapped_plot_data.numeric.at("twice").at(2).y == 6);
    }
    window.close();
  } else if (mode == "remove-bag") {
    std::vector<std::string> names;
    for (const auto& name : window._mapped_plot_data.getAllNames())
      if (name.find("bag/") == 0) names.push_back(name);
    CHECK(!names.empty());
    window.onDeleteMultipleCurves(names);
    window.close();
  } else if (mode == "verify-removed") {
    CHECK(window._loaded_datafiles_history.size() == 1);
    CHECK(window._mapped_plot_data.numeric.size() == 778);
    window.close();
  } else if (mode == "stopped-live") {
    auto live = window._mapped_plot_data.addNumeric("unrecorded-stream");
    live->second.pushBack({100, 1});
    CHECK(window._main_tabbed_widget->currentTab()->plotAt(0)->addCurve("unrecorded-stream"));
    CHECK(!window.saveLastSession());
    window.close();
    CHECK(bytes(session) == before);
  } else if (mode == "live") {
    auto streamer = std::make_shared<FakeStreamer>();
    auto publisher = std::make_shared<FakePublisher>();
    window._data_streamer[streamer->name()] = streamer;
    window._state_publisher[publisher->name()] = publisher;
    auto manual = window.layoutDocument(root, true, true, false);
    CHECK(manual.toByteArray().contains("do-not-persist"));
    auto automatic = window.layoutDocument(root, true, true, true);
    CHECK(!automatic.toByteArray().contains("do-not-persist"));
    CHECK(automatic.elementsByTagName("previouslyLoaded_Streamer").isEmpty());
    window._restoring_session = true;
    window._autostart_publishers = true;
    window.loadPluginState(manual.documentElement());
    CHECK(streamer->calls == 0 && publisher->calls == 0);
    window._restoring_session = false;
    window._active_streamer_plugin = streamer;
    CHECK(!window.saveLastSession());
    window._active_streamer_plugin.reset();
    window.close();
  } else if (mode == "empty") {
    window.deleteAllData();
    // A valid empty session may retain empty plotting panes.
    window.close();
    QDomDocument doc;
    CHECK(doc.setContent(bytes(session)));
    CHECK(doc.documentElement().firstChildElement("previouslyLoaded_Datafiles").firstChild().isNull());
  } else if (mode == "verify-empty" || mode == "disabled" || mode == "start-empty" || mode == "clear") {
    CHECK(window._mapped_plot_data.numeric.empty());
    window.close();
    if (mode == "disabled") CHECK(bytes(session) == before);
    if (mode == "clear") CHECK(!QFile::exists(session));
  } else if (mode == "failure" || mode == "protected") {
    CHECK(!window._session_saving_allowed);
    CHECK(window._session_store->blocked());
    CHECK(!window.saveLastSession());
    window.close();
    CHECK(bytes(session) == before);
  } else if (mode == "explicit" || mode == "explicit-layout" || mode == "explicit-data") {
    CHECK(window._loaded_datafiles_history.size() == 1);
    CHECK(window._loaded_datafiles_history.front().prefix.isEmpty());
    CHECK(!window._mapped_plot_data.numeric.count("twice"));
    window.close();
  } else if (mode == "close-release") {
    window.close();
    SessionStore reopened(QFileInfo(session).absolutePath());
    CHECK(reopened.acquire());
  } else if (mode == "second") {
    CHECK(!window._session_store->ownsLock());
    CHECK(!window.saveLastSession());
    window.close();
    CHECK(bytes(session) == before);
  } else if (mode == "concurrent") {
    CHECK(window._session_store->ownsLock());
    QProcess second;
    second.start(app.applicationFilePath(), {"second"});
    CHECK(second.waitForFinished(30000));
    CHECK(second.exitCode() == 0);
    CHECK(bytes(session) == before);
    window.close();
  } else {
    qCritical() << "Unknown mode" << mode;
    return 3;
  }
  CHECK(!unexpected_dialog);
  qInfo() << "PASS" << mode;
  return 0;
}
