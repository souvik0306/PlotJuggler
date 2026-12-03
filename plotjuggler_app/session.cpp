/* SPDX-License-Identifier: MPL-2.0 */
#include "mainwindow.h"
#include <QApplication>
#include <QInputDialog>
#include <QMessageBox>
#include <QScopedValueRollback>
#include <QSettings>
#include <QStandardPaths>
#include <QStatusBar>
#include <cmath>

void MainWindow::initializeSession(const QCommandLineParser& parser)
{
  _session_store.reset(new SessionStore(
      QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + "/session"));
  auto menu = ui->menuFile->addMenu(tr("Session recovery"));
  auto restore = menu->addAction(tr("Restore last session at startup"));
  restore->setCheckable(true);
  restore->setChecked(QSettings().value("MainWindow.restoreLastSession", false).toBool());
  connect(restore, &QAction::toggled, this, [this](bool enabled) {
    QSettings().setValue("MainWindow.restoreLastSession", enabled);
    if (enabled)
    {
      if (!_session_store->acquire())
        QMessageBox::warning(this, tr("Session recovery"),
                             tr("Another instance owns session recovery, or its "
                                "directory is not writable."));
      else
      {
        _session_saving_allowed = !_test_option && !_session_store->blocked();
        _session_timer->start();
      }
    }
  });
  auto autosave = menu->addAction(tr("Save recovery snapshot periodically"));
  autosave->setCheckable(true);
  autosave->setChecked(QSettings().value("MainWindow.autoSaveSession", true).toBool());
  connect(autosave, &QAction::toggled, this, [](bool enabled) {
    QSettings().setValue("MainWindow.autoSaveSession", enabled);
  });
  connect(menu->addAction(tr("Recovery interval…")), &QAction::triggered, this, [this]() {
    bool ok = false;
    int seconds = QInputDialog::getInt(
        this, tr("Session recovery"), tr("Seconds between snapshots:"),
        QSettings().value("MainWindow.autoSaveIntervalSeconds", 30).toInt(), 5, 86400, 1,
        &ok);
    if (ok)
    {
      QSettings().setValue("MainWindow.autoSaveIntervalSeconds", seconds);
      _session_timer->setInterval(seconds * 1000);
    }
  });
  connect(menu->addAction(tr("Use current workspace as new session")),
          &QAction::triggered, this, [this, restore]() {
            if (_session_store->acquire() && _session_store->unblock())
            {
              restore->setChecked(true);
              _session_saving_allowed = !_test_option;
              saveLastSession();
            }
          });
  connect(menu->addAction(tr("Clear recovery snapshot")), &QAction::triggered, this,
          [this]() {
            if (_session_store->acquire() && _session_store->clear())
            {
              // Do not immediately recreate the cleared document on exit.
              _session_saving_allowed = false;
            }
            else
            {
              QMessageBox::warning(this, tr("Session recovery"),
                                   tr("Could not clear the recovery snapshot."));
            }
          });

  _session_timer = new QTimer(this);
  _session_timer->setInterval(
      qBound(5, QSettings().value("MainWindow.autoSaveIntervalSeconds", 30).toInt(),
             86400) *
      1000);
  connect(_session_timer, &QTimer::timeout, this, [this]() {
    if (QSettings().value("MainWindow.autoSaveSession", true).toBool() &&
        !QApplication::activeModalWidget() && !QApplication::activePopupWidget())
      saveLastSession();
  });

  const bool clear = parser.isSet("clear-session");
  const bool start_empty = parser.isSet("start-empty");
  const bool explicit_input = parser.isSet("datafile") || parser.isSet("layout") ||
                              parser.isSet("test") || parser.isSet("start_streamer") ||
                              parser.isSet("publish");
  const bool enabled = restore->isChecked();
  _session_saving_allowed = !parser.isSet("test");
  if (enabled || clear || start_empty)
  {
    if (!_session_store->acquire())
    {
      _session_saving_allowed = false;
      statusBar()->showMessage(tr("Session recovery is unavailable (another instance or "
                                  "an unwritable directory)."));
      return;
    }
    if (clear)
    {
      _session_saving_allowed = false;
      if (!_session_store->clear())
        QMessageBox::warning(this, tr("Session recovery"),
                             tr("Could not clear the recovery snapshot."));
    }
    else if (start_empty)
    {
      _session_saving_allowed = _session_store->unblock();
    }
    else if (enabled && !explicit_input && _session_store->exists())
    {
      if (_session_store->blocked())
      {
        _session_saving_allowed = false;
        statusBar()->showMessage(tr("Recovery snapshot protected after an incomplete "
                                    "restore. Use Session recovery to start a new "
                                    "session."));
      }
      else
      {
        restoreLastSession();
      }
    }
  }
  if (_test_option)
    _session_saving_allowed = false;
  _session_timer->start();
}

bool MainWindow::saveLastSession()
{
  if (!_session_store || !_session_saving_allowed || _session_busy ||
      _restoring_session || _active_streamer_plugin || !_session_store->ownsLock() ||
      !QSettings().value("MainWindow.restoreLastSession", false).toBool())
    return false;
  QScopedValueRollback<bool> busy(_session_busy, true);
  QDomDocument doc;
  try
  {
    doc = layoutDocument(QFileInfo(_session_store->path()).absolutePath(), true, true,
                         true);
  }
  catch (const std::exception&)
  {
    statusBar()->showMessage(tr("Could not serialize session recovery; the previous "
                                "snapshot was preserved."));
    return false;
  }
  // Stopping a stream leaves its signals in memory. Do not replace a useful
  // recorded-file snapshot with plots or scripts that cannot be reconstructed.
  std::unordered_set<std::string> restorable;
  for (const auto& entry : _session_file_series)
    restorable.insert(entry.second.begin(), entry.second.end());
  auto snippets = GetSnippetsFromXML(doc.documentElement().firstChildElement("customMathE"
                                                                             "quations"));
  while (!snippets.empty())
  {
    bool progress = false;
    for (auto it = snippets.begin(); it != snippets.end();)
    {
      bool available = restorable.count(it->second.linked_source.toStdString());
      for (const auto& source : it->second.additional_sources)
        available = available && restorable.count(source.toStdString());
      if (available)
      {
        restorable.insert(it->second.alias_name.toStdString());
        it = snippets.erase(it);
        progress = true;
      }
      else
        ++it;
    }
    if (!progress)
      return false;
  }
  const auto curves = doc.elementsByTagName("curve");
  for (int i = 0; i < curves.size(); i++)
  {
    auto curve = curves.at(i).toElement();
    const auto attributes = curve.hasAttribute("curve_x") ?
                                QStringList{ "curve_x", "curve_y" } :
                                QStringList{ "name" };
    for (const auto& attribute : attributes)
      if (!restorable.count(curve.attribute(attribute).toStdString()))
        return false;
  }
  auto state = doc.createElement("session");
  state.setAttribute("version", 1);
  state.setAttribute("tracker", QString::number(_tracker_time, 'g', 17));
  state.setAttribute("splitter",
                     QString::fromLatin1(ui->mainSplitter->saveState().toBase64()));
  state.setAttribute("geometry", QString::fromLatin1(saveGeometry().toBase64()));
  state.setAttribute("windowState", QString::fromLatin1(saveState().toBase64()));
  doc.documentElement().appendChild(state);
  if (!_session_store->write(doc.toByteArray(2)))
  {
    statusBar()->showMessage(tr("Could not save session recovery; the previous snapshot "
                                "was preserved."));
    return false;
  }
  return true;
}

bool MainWindow::restoreLastSession()
{
  _session_saving_allowed = false;
  // Mark before entering any loader: killing the process during restore must
  // not cause a retry loop or replace the last committed XML on the next run.
  if (!_session_store->protect())
  {
    QMessageBox::warning(this, tr("Session recovery"),
                         tr("Could not protect the recovery snapshot. Restoration was "
                            "skipped."));
    return false;
  }
  QScopedValueRollback<bool> restoring(_restoring_session, true);
  QScopedValueRollback<bool> busy(_session_busy, true);
  QDomDocument doc;
  QString error;
  bool ok = _session_store->read(doc, error);
  if (ok)
  {
    const auto files = doc.documentElement().firstChildElement("previouslyLoaded_"
                                                               "Datafiles");
    for (auto file = files.firstChildElement("fileInfo"); !file.isNull();
         file = file.nextSiblingElement("fileInfo"))
    {
      const auto path = file.attribute("filename");
      const auto plugin = file.firstChildElement("plugin").attribute("ID");
      if (!QFileInfo(path).isAbsolute() || !QFileInfo(path).isReadable() ||
          !QFileInfo(path).isFile() || !_data_loader.count(plugin))
      {
        ok = false;
        error = tr("Missing file or loader: %1 (%2)").arg(path, plugin);
        break;
      }
      if (plugin == "DataLoad ROS bags" && file.firstChildElement("plugin")
                                               .firstChildElement("selected_topics")
                                               .attribute("value")
                                               .trimmed()
                                               .isEmpty())
      {
        ok = false;
        error = tr("The ROS bag has no saved topic selection: %1").arg(path);
        break;
      }
    }
  }
  if (ok)
  {
    try
    {
      ok = loadLayoutFromFile(_session_store->path());
    }
    catch (const std::exception& ex)
    {
      ok = false;
      error = QString::fromUtf8(ex.what());
    }
  }
  if (ok)
  {
    const auto state = doc.documentElement().firstChildElement("session");
    restoreGeometry(QByteArray::fromBase64(state.attribute("geometry").toLatin1()));
    restoreState(QByteArray::fromBase64(state.attribute("windowState").toLatin1()));
    ui->mainSplitter->restoreState(
        QByteArray::fromBase64(state.attribute("splitter").toLatin1()));
    bool valid = false;
    double tracker = state.attribute("tracker").toDouble(&valid);
    if (valid && std::isfinite(tracker))
    {
      tracker =
          qBound(ui->timeSlider->getMinimum(), tracker, ui->timeSlider->getMaximum());
      ui->timeSlider->setRealValue(tracker);
      onTimeSlider_valueChanged(tracker);
    }
    ok = _session_store->unblock();
  }
  _session_saving_allowed = ok;
  if (!ok)
  {
    QMessageBox::warning(this, tr("Session recovery"),
                         tr("The last session could not be fully restored. %1\n\n"
                            "The recovery snapshot is protected and will not be retried "
                            "automatically. "
                            "Use File → Session recovery → Use current workspace as new "
                            "session, "
                            "or launch with --start-empty to begin again.")
                             .arg(error));
  }
  return ok;
}
