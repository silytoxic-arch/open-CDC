#pragma once

#if defined(__APPLE__)
#include "core/FilePairRecovery.h"
#endif

#include <QByteArray>
#include <QList>
#include <QPlainTextEdit>
#include <QString>
#include <QTextDocument>

class QLabel;

namespace opencdc::gui {

/// Read-only HDL source viewer with a line-number gutter and line highlight.
class SourceViewer final : public QPlainTextEdit {
    Q_OBJECT

public:
    explicit SourceViewer(QWidget* parent = nullptr);

    /// Opens `file` and highlights `line` (1-based). On macOS, revalidates the displayed file.
    /// Returns false if the file cannot be read.
    bool showLocation(const QString& file, int line);
    /// Refreshes the displayed file and clears its highlight if the text changed.
    void refreshCurrentFile();
    void clearLocation();
    /// Selects the next literal match, wrapping at the edge of the displayed file.
    [[nodiscard]] bool findText(const QString& text, QTextDocument::FindFlags flags);

    [[nodiscard]] const QString& currentFile() const noexcept { return currentFile_; }
    [[nodiscard]] int highlightedLine() const noexcept { return highlightedLine_; }
#if defined(__APPLE__)
    [[nodiscard]] bool canGoBack() const noexcept { return historyIndex_ > 0; }
    [[nodiscard]] bool canGoForward() const noexcept { return historyIndex_ + 1 < history_.size(); }
    void goBack();
    void goForward();
#endif

    int lineNumberAreaWidth() const;
    void paintLineNumbers(QPaintEvent* event);

signals:
    void fileChanged(const QString& file);
#if defined(__APPLE__)
    void historyChanged();
    void sourceUnavailable(const QString& file);
    void sourceAnchorChanged(const QString& file);
#endif

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    bool loadFile(const QString& file);
    void highlightLocation(int line);
    void clearSource();
    void showUnavailable(const QString& file);
    void updateLineNumberAreaWidth();
    void updateLineNumberArea(const QRect& rect, int dy);

    QWidget* lineNumberArea_;
    QString currentFile_;
    QByteArray textDigest_;
    int highlightedLine_ = 0;
#if defined(__APPLE__)
    std::optional<::opencdc::detail::FileStamp> displayedStamp_;
    QByteArray displayedByteDigest_;
    struct HistoryLocation {
        QString file;
        QByteArray digest;
        int line;
        bool operator==(const HistoryLocation&) const = default;
    };
    void rememberLocation();
    void navigateHistory(qsizetype step);
    QList<HistoryLocation> history_;
    qsizetype historyIndex_ = -1;
#endif
};

} // namespace opencdc::gui
