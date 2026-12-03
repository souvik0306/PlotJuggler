#include "session_store.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>
#include <QProcess>

class SessionStoreTest : public QObject
{
  Q_OBJECT
private slots:
  void roundTrip()
  {
    QTemporaryDir dir;
    const auto path = dir.path() + "/private";
    {
      SessionStore store(path);
      QVERIFY(store.acquire());
      QVERIFY(store.write("<root><tabbed_widget/><session version='1'/></root>"));
      QDomDocument doc;
      QString error;
      QVERIFY2(store.read(doc, error), qPrintable(error));
      QCOMPARE(doc.documentElement().tagName(), QString("root"));
      const auto permissions = QFile::permissions(store.path());
      QVERIFY(!(permissions & (QFile::ReadGroup | QFile::WriteGroup | QFile::ReadOther |
                               QFile::WriteOther)));
    }
    SessionStore reopened(path);
    QVERIFY(reopened.acquire());
    QVERIFY(reopened.exists());
  }

  void concurrentInstances()
  {
    QTemporaryDir dir;
    SessionStore first(dir.path()), second(dir.path());
    QVERIFY(first.acquire());
    QVERIFY(first.write("first"));
    QVERIFY(!second.acquire());
    QVERIFY(!second.write("second"));
    QVERIFY(!second.clear());
    QVERIFY(!second.protect());
    QFile file(first.path());
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QByteArray("first"));
  }

  void failedRestoreProtection()
  {
    QTemporaryDir dir;
    {
      SessionStore store(dir.path());
      QVERIFY(store.acquire());
      QVERIFY(store.write("last good snapshot"));
      QVERIFY(store.protect());
      QVERIFY(!store.write("partial restore"));
    }
    SessionStore restarted(dir.path());
    QVERIFY(restarted.acquire());
    QVERIFY(restarted.blocked());
    QFile file(restarted.path());
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QByteArray("last good snapshot"));
    QVERIFY(restarted.unblock());
    QVERIFY(restarted.write("new session"));
  }

  void invalidXml_data()
  {
    QTest::addColumn<QByteArray>("bytes");
    QTest::newRow("truncated") << QByteArray("<root>");
    QTest::newRow("wrong-root") << QByteArray("<other/>");
    QTest::newRow("missing-layout") << QByteArray("<root><session version='1'/></root>");
    QTest::newRow("future-version") << QByteArray("<root><tabbed_widget/><session "
                                                  "version='2'/></root>");
  }
  void invalidXml()
  {
    QFETCH(QByteArray, bytes);
    QTemporaryDir dir;
    SessionStore store(dir.path());
    QVERIFY(store.acquire());
    QVERIFY(store.write(bytes));
    QDomDocument doc;
    QString error;
    QVERIFY(!store.read(doc, error));
    QVERIFY(!error.isEmpty());
    QFile file(store.path());
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), bytes);
  }

  void intentionalEmptyAndClear()
  {
    QTemporaryDir dir;
    SessionStore store(dir.path());
    QVERIFY(store.acquire());
    const QByteArray empty("<root><tabbed_widget/><previouslyLoaded_Datafiles/><session "
                           "version='1'/></root>");
    QVERIFY(store.write(empty));
    QFile unchanged(store.path());
    QVERIFY(unchanged.open(QIODevice::ReadWrite));
    const auto stamp = QDateTime::fromSecsSinceEpoch(946684800);
    QVERIFY(unchanged.setFileTime(stamp, QFileDevice::FileModificationTime));
    unchanged.close();
    QVERIFY(store.write(empty));
    QCOMPARE(QFileInfo(store.path()).lastModified(), stamp);
    QDomDocument doc;
    QString error;
    QVERIFY(store.read(doc, error));
    QVERIFY(doc.documentElement()
                .firstChildElement("previouslyLoaded_Datafiles")
                .firstChild()
                .isNull());
    QVERIFY(store.protect());
    QVERIFY(store.clear());
    QVERIFY(!store.exists());
    QVERIFY(!store.blocked());
    QVERIFY(store.write(empty));
  }

  void failedWritePreservesSnapshot()
  {
    QTemporaryDir dir;
    SessionStore store(dir.path() + "/private");
    QVERIFY(store.acquire());
    QVERIFY(store.write("original"));
    QVERIFY(QFile::setPermissions(dir.path() + "/private",
                                  QFile::ReadOwner | QFile::ExeOwner));
    QVERIFY(!store.write("replacement"));
    QFile file(store.path());
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QByteArray("original"));
    QVERIFY(QFile::setPermissions(
        dir.path() + "/private", QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
  }
};
QTEST_GUILESS_MAIN(SessionStoreTest)
#include "session_store_test.moc"
