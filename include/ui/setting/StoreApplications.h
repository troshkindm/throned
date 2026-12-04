#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

class QSettings;

// Microsoft Store packages as programs a routing rule can name. Plain files and settings in, so it is tested off Windows too.
namespace InstalledApplications {

struct StoreManifest {
    // Empty when the manifest only points at a resource string.
    QString displayName;
    // As declared: relative to the package folder, with backslashes.
    QStringList executables;
};
StoreManifest ParseStoreManifest(const QByteArray &xml);

struct StoreProgram {
    QString name;
    // Both empty for a package whose manifest names no program or cannot be read.
    QString executable;
    QString path;
    QString package;
};
// One entry per program of every package under `repository`, whose groups are package full names.
QList<StoreProgram> StorePrograms(QSettings &repository, const QString &defaultRoot);

} // namespace InstalledApplications
