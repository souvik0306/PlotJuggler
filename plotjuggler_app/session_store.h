/* SPDX-License-Identifier: MPL-2.0 */
#ifndef PJ_SESSION_STORE_H
#define PJ_SESSION_STORE_H

#include <QDir>
#include <QDomDocument>
#include <QFile>
#include <QLockFile>
#include <QSaveFile>
#include <memory>

// Own the lock for the entire application lifetime, including reads. A failed
// restore leaves a durable marker so the next launch neither retries nor saves
// a partial workspace over the recovery document.
class SessionStore
{
public:
  explicit SessionStore(QString directory) : _directory(std::move(directory))
  {
  }

  QString path() const
  {
    return _directory + "/last_session.xml";
  }
  bool exists() const
  {
    return QFile::exists(path());
  }
  bool blocked() const
  {
    return QFile::exists(path() + ".blocked");
  }
  bool ownsLock() const
  {
    return _lock && _lock->isLocked();
  }

  bool acquire()
  {
    if (ownsLock())
      return true;
    if (!QDir().mkpath(_directory) ||
        !QFile::setPermissions(_directory,
                               QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner))
      return false;
    _lock.reset(new QLockFile(path() + ".lock"));
    // Never steal a lock from a still-running process just because it is old.
    _lock->setStaleLockTime(0);
    return _lock->tryLock(0);
  }

  bool protect()
  {
    if (!ownsLock())
      return false;
    QSaveFile marker(path() + ".blocked");
    marker.setDirectWriteFallback(false);
    return marker.open(QIODevice::WriteOnly) &&
           marker.setPermissions(QFile::ReadOwner | QFile::WriteOwner) &&
           marker.write("Restore incomplete; use Start a new session to reset.\n") > 0 &&
           marker.commit();
  }

  bool unblock()
  {
    return ownsLock() && (!blocked() || QFile::remove(path() + ".blocked"));
  }

  bool clear()
  {
    if (!ownsLock() || (exists() && !QFile::remove(path())))
      return false;
    _last_bytes.clear();
    return unblock();
  }

  bool read(QDomDocument& document, QString& error) const
  {
    if (!ownsLock())
    {
      error = "Session is in use by another instance.";
      return false;
    }
    QFile file(path());
    int line = 0, column = 0;
    if (!file.open(QIODevice::ReadOnly))
    {
      error = file.errorString();
      return false;
    }
    if (!document.setContent(&file, false, &error, &line, &column))
      return false;
    const auto root = document.documentElement();
    if (root.tagName() != "root" || root.firstChildElement("tabbed_widget").isNull() ||
        root.firstChildElement("session").attribute("version") != "1")
    {
      error = "Unsupported or incomplete session XML.";
      return false;
    }
    return true;
  }

  bool write(const QByteArray& bytes)
  {
    if (!ownsLock() || blocked())
      return false;
    if (bytes == _last_bytes && exists())
      return true;
    QSaveFile file(path());
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) ||
        !file.setPermissions(QFile::ReadOwner | QFile::WriteOwner) ||
        file.write(bytes) != bytes.size() || !file.commit())
      return false;
    _last_bytes = bytes;
    return true;
  }

private:
  QString _directory;
  std::unique_ptr<QLockFile> _lock;
  QByteArray _last_bytes;
};
#endif
