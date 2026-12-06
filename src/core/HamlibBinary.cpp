#include "core/HamlibBinary.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QStringList>
#include <QThread>

#include <algorithm>

#ifdef Q_OS_UNIX
#include <cerrno>
#include <cstring>
#include <signal.h>
#endif
#ifdef Q_OS_MACOS
#include <sys/sysctl.h>
#endif

namespace Contestprogramm {

QString findHamlibBinary(const QString& name)
{
    // PATH first: an operator who installed Hamlib somewhere unusual
    // and put it on PATH has already answered this question.
    const QString onPath = QStandardPaths::findExecutable(name);
    if (!onPath.isEmpty()) {
        return onPath;
    }

    static const QStringList kDirs = {
        QStringLiteral("/opt/homebrew/bin"),   // Apple silicon Homebrew
        QStringLiteral("/usr/local/bin"),      // Intel Homebrew, and most else
        QStringLiteral("/opt/local/bin"),      // MacPorts
        QStringLiteral("/usr/bin"),
    };
    for (const QString& dir : kDirs) {
        const QString candidate = dir + QLatin1Char('/') + name;
        if (QFileInfo(candidate).isExecutable()) {
            return candidate;
        }
    }
    return {};
}

#ifdef Q_OS_UNIX
namespace {
// Die Befehlszeile eines Prozesses; leer, wenn es ihn nicht mehr gibt.
// Direkt vom System, ohne ps (setuid, in einer Sandbox verboten).
QStringList befehlszeile(pid_t pid)
{
    QStringList teile;
#ifdef Q_OS_MACOS
    int mib[3] = {CTL_KERN, KERN_PROCARGS2, static_cast<int>(pid)};
    size_t groesse = 0;
    if (sysctl(mib, 3, nullptr, &groesse, nullptr, 0) != 0 || groesse <= sizeof(int)) {
        return teile;
    }
    QByteArray puffer(static_cast<qsizetype>(groesse), '\0');
    if (sysctl(mib, 3, puffer.data(), &groesse, nullptr, 0) != 0) {
        return teile;
    }
    puffer.truncate(static_cast<qsizetype>(groesse));
    int anzahl = 0;
    std::memcpy(&anzahl, puffer.constData(), sizeof(anzahl));
    // Aufbau: Anzahl, Programmpfad, Fuell-Nullen, Argumente, Umgebung.
    qsizetype i = puffer.indexOf('\0', sizeof(anzahl));
    while (i >= 0 && i < puffer.size() && puffer.at(i) == '\0') {
        ++i;
    }
    while (i >= 0 && i < puffer.size() && teile.size() < anzahl) {
        const qsizetype ende = puffer.indexOf('\0', i);
        if (ende < 0) {
            break;
        }
        teile << QString::fromLocal8Bit(puffer.mid(i, ende - i));
        i = ende + 1;
    }
#else
    QFile datei(QStringLiteral("/proc/%1/cmdline").arg(pid));
    if (datei.open(QIODevice::ReadOnly)) {
        for (const QByteArray& teil : datei.readAll().split('\0')) {
            if (!teil.isEmpty()) {
                teile << QString::fromLocal8Bit(teil);
            }
        }
    }
#endif
    return teile;
}
} // namespace
#endif

void merkeHelfer(const QString& zettel, qint64 helferPid)
{
    if (zettel.isEmpty()) {
        return;
    }
    QFile datei(zettel);
    if (datei.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        datei.write(QByteArray::number(helferPid) + ' '
                    + QByteArray::number(QCoreApplication::applicationPid()) + '\n');
    }
}

void vergissHelfer(const QString& zettel)
{
    if (!zettel.isEmpty()) {
        QFile::remove(zettel);
    }
}

bool raeumeVerwaistenHelfer(const QString& zettel, const QString& name, quint16 port)
{
#ifdef Q_OS_UNIX
    QFile datei(zettel);
    if (zettel.isEmpty() || !datei.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QList<QByteArray> teile = datei.readAll().trimmed().split(' ');
    if (teile.size() != 2) {
        return false;
    }
    const auto helfer = static_cast<pid_t>(teile.at(0).toLongLong());
    const auto starter = static_cast<pid_t>(teile.at(1).toLongLong());
    // 0 und 1 nie anfassen; lebt der Starter noch, ist nichts verwaist.
    if (helfer <= 1 || starter <= 1 || ::kill(starter, 0) == 0 || errno != ESRCH) {
        return false;
    }
    // Die Nummer kann laengst jemand anderem gehoeren: nur unser Befehl
    // mit unserem Port ("-t", nicht "-T").
    const QStringList zeile = befehlszeile(helfer);
    const qsizetype t = zeile.indexOf(QStringLiteral("-t"));
    if (t < 0 || t + 1 >= zeile.size() || zeile.at(t + 1) != QString::number(port)
        || std::none_of(zeile.cbegin(), zeile.cbegin() + t,
                        [&name](const QString& teil) { return teil.contains(name); })) {
        return false;
    }
    if (::kill(helfer, SIGTERM) != 0) {
        return false;
    }
    for (int i = 0; i < 40 && ::kill(helfer, 0) == 0; ++i) {
        QThread::msleep(50);
    }
    vergissHelfer(zettel);
    return true;
#else
    Q_UNUSED(zettel)
    Q_UNUSED(name)
    Q_UNUSED(port)
    return false;
#endif
}

} // namespace Contestprogramm
