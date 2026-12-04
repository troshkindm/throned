#include "include/ui/setting/StoreApplications.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QXmlStreamReader>

namespace InstalledApplications {

StoreManifest ParseStoreManifest(const QByteArray &xml) {
    StoreManifest manifest;
    QXmlStreamReader reader(xml);
    bool inProperties = false;
    while (!reader.atEnd()) {
        const auto token = reader.readNext();
        const bool properties = reader.name() == QLatin1String("Properties");
        if (token == QXmlStreamReader::EndElement && properties) inProperties = false;
        if (token != QXmlStreamReader::StartElement) continue;
        if (properties) {
            inProperties = true;
        } else if (inProperties && reader.name() == QLatin1String("DisplayName")) {
            const QString name = reader.readElementText().trimmed();
            if (!name.startsWith(QLatin1String("ms-resource:"), Qt::CaseInsensitive)) manifest.displayName = name;
        } else if (reader.name() == QLatin1String("Application")) {
            // A hosted web app declares a start page and no program of its own.
            const QString executable = reader.attributes().value(QLatin1String("Executable")).toString().trimmed();
            if (!executable.isEmpty() && !manifest.executables.contains(executable, Qt::CaseInsensitive)) manifest.executables.append(executable);
        }
    }
    return manifest;
}

QList<StoreProgram> StorePrograms(QSettings &repository, const QString &defaultRoot) {
    QList<StoreProgram> programs;
    for (const QString &package: repository.childGroups()) {
        const QString family = package.section(QLatin1Char('_'), 0, 0);
        QString root = repository.value(package + QStringLiteral("/PackageRootFolder")).toString();
        if (root.isEmpty() && !defaultRoot.isEmpty()) root = defaultRoot + QLatin1Char('/') + package;
        StoreManifest manifest;
        if (QFile file(root + QStringLiteral("/AppxManifest.xml")); !root.isEmpty() && file.open(QIODevice::ReadOnly))
            manifest = ParseStoreManifest(file.readAll());
        if (manifest.executables.isEmpty()) {
            programs.append({family, {}, {}, package});
            continue;
        }
        const QString name = manifest.displayName.isEmpty() ? family : manifest.displayName;
        for (QString relative: std::as_const(manifest.executables)) {
            relative.replace(QLatin1Char('\\'), QLatin1Char('/'));
            const QString path = QDir::toNativeSeparators(QDir::cleanPath(root + QLatin1Char('/') + relative));
            programs.append({name, QFileInfo(relative).fileName(), path, package});
        }
    }
    return programs;
}

} // namespace InstalledApplications
