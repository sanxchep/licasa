#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QUrl>
#include <QVariant>

#include <algorithm>

namespace {

// Leaves room for QSaveFile's temporary suffix within a 255-byte name.
constexpr qsizetype kMaximumNameBytes = 248;

QString shortened(QString stem, qsizetype bytes)
{
    while (!stem.isEmpty() && QFile::encodeName(stem).size() > bytes) {
        stem.chop(1);
        if (!stem.isEmpty() && stem.back().isHighSurrogate()) {
            stem.chop(1);
        }
    }
    return stem;
}

// The window a dialog belongs to. Its parentWindow is set only if QML set it or
// while it is open, so fall back to the item that declares it.
QWindow* hostWindow(const QObject* dialog)
{
    auto* window = dialog->property("parentWindow").value<QWindow*>();
    for (auto* parent = dialog->parent(); !window && parent; parent = parent->parent()) {
        if (const auto* item = qobject_cast<QQuickItem*>(parent)) {
            window = item->window();
        }
    }
    return window;
}

class DestinationPicker final : public QObject {
    Q_OBJECT

  public:
    // The suggested file, or the next free "name-2" form of it, so that a default
    // save never proposes replacing a file.
    Q_INVOKABLE QUrl freeName(const QUrl& suggestion) const
    {
        if (!suggestion.isLocalFile()) {
            return suggestion;
        }
        const QFileInfo wanted(suggestion.toLocalFile());
        const QString suffix =
            wanted.suffix().isEmpty() ? QString() : QLatin1Char('.') + wanted.suffix();
        const QString stem = wanted.fileName().chopped(suffix.size());
        for (int number = 1; number < 1000; ++number) {
            const QString ending =
                number == 1 ? suffix : QStringLiteral("-%1").arg(number) + suffix;
            const QString name =
                shortened(stem, kMaximumNameBytes - QFile::encodeName(ending).size()) + ending;
            const QFileInfo candidate(wanted.dir(), name);
            if (!candidate.exists() && !candidate.isSymLink()) {
                return name == wanted.fileName()
                           ? suggestion
                           : QUrl::fromLocalFile(candidate.absoluteFilePath());
            }
        }
        return suggestion;
    }

    Q_INVOKABLE bool exists(const QUrl& destination) const
    {
        const QFileInfo info(destination.toLocalFile());
        return destination.isLocalFile() && (info.exists() || info.isSymLink());
    }

    // Where Licasa shows its own question about a picker's destination.
    Q_INVOKABLE QQuickItem* hostItem(QObject* dialog) const
    {
        const auto* window = dialog ? qobject_cast<QQuickWindow*>(hostWindow(dialog)) : nullptr;
        return window ? window->contentItem() : nullptr;
    }

    Q_INVOKABLE void syncFileName(QObject* dialog, const QUrl& selection) const
    {
        // Qt's fallback picker (seen with 6.8 and 6.10) updates selectedFile
        // when it opens, but only updates the text field if the target already
        // exists. The field can therefore still contain a previous session's
        // typed name. A name left focused when Escape closed the picker is also
        // committed while it reopens, replacing this selection, so the picker
        // cannot be recognised by its selected file.
        if (!dialog || !dialog->property("visible").toBool() || !selection.isLocalFile()) {
            return;
        }
        const auto& backends = dialog->children();
        if (std::none_of(backends.cbegin(), backends.cend(), [](const QObject* child) {
                return child->inherits("QQuickPlatformFileDialog");
            })) {
            return;
        }

        const auto* window = hostWindow(dialog);
        if (!window) {
            return;
        }

        const auto title = dialog->property("title");
        QObject* picker = nullptr;
        for (auto* child : window->children()) {
            if (child->inherits("QQuickFileDialogImpl") && child->property("visible").toBool() &&
                child->property("title") == title) {
                if (picker) {
                    return;
                }
                picker = child;
            }
        }
        if (picker) {
            auto* field = picker->findChild<QQuickItem*>(QStringLiteral("fileNameTextField"));
            if (field && field->isVisible()) {
                picker->setProperty("selectedFile", selection);
                field->setProperty("text", selection.fileName());
            }
        }
    }
};

void registerDestinationPicker()
{
    qmlRegisterSingletonType<DestinationPicker>(
        "Licasa.DialogSupport", 1, 0, "DestinationPicker",
        [](QQmlEngine*, QJSEngine*) -> QObject* { return new DestinationPicker; });
}

} // namespace

Q_COREAPP_STARTUP_FUNCTION(registerDestinationPicker)

#include "destination_picker.moc"
