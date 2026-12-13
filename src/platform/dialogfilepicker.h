#pragma once

#include "filepicker.h"

// The system's own open and save dialogs through Qt Widgets (macOS, where
// there is no desktop portal).
class DialogFilePicker : public FilePicker {
    Q_OBJECT

public:
    using FilePicker::FilePicker;
    void open(const QString &purpose, const QString &title, const QList<FileFilter> &filters, bool multiple) override;
    void save(const QString &purpose, const QString &title, const QString &suggestedPath, const FileFilter &filter) override;
    void openFolder(const QString &purpose, const QString &title, const QString &startFolder) override;
};
