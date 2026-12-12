#include "gui/SourceViewer.h"

#include "core/PathUtil.h"
#include "core/TextEncoding.h"

#include <QCryptographicHash>
#include <QFontDatabase>
#include <QPainter>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextStream>

#include <string_view>

#if defined(__APPLE__)
#include <sys/mount.h>
#include <sys/stat.h>
#endif

namespace opencdc::gui {

namespace {

#if defined(__APPLE__)
constexpr qsizetype kSourceHistoryLimit = 100;

std::optional<::opencdc::detail::FileStamp> sourceStamp(const std::filesystem::path& path) {
    struct stat info {};
    if (::stat(path.c_str(), &info) != 0 || !S_ISREG(info.st_mode))
        return std::nullopt;
    return ::opencdc::detail::fileStamp(info);
}

bool canCacheSourceStamp(const std::filesystem::path& path, const ::opencdc::detail::FileStamp& stamp) {
    // A same-size edit can preserve mtime and share a coarse ctime with the old revision.
    struct statfs volume {};
    return stamp.changedNanoseconds != 0 && ::statfs(path.c_str(), &volume) == 0 &&
           std::string_view(volume.f_fstypename) == "apfs";
}
#endif

QByteArray sourceDigest(std::string_view bytes) {
    return QCryptographicHash::hash(QByteArrayView(bytes.data(), static_cast<qsizetype>(bytes.size())),
                                    QCryptographicHash::Sha256);
}

class LineNumberArea final : public QWidget {
public:
    explicit LineNumberArea(SourceViewer* viewer) : QWidget(viewer), viewer_(viewer) {}
    QSize sizeHint() const override { return {viewer_->lineNumberAreaWidth(), 0}; }

protected:
    void paintEvent(QPaintEvent* event) override { viewer_->paintLineNumbers(event); }

private:
    SourceViewer* viewer_;
};

} // namespace

SourceViewer::SourceViewer(QWidget* parent)
    : QPlainTextEdit(parent), lineNumberArea_(new LineNumberArea(this)) {
    setReadOnly(true);
    setLineWrapMode(QPlainTextEdit::NoWrap);
    setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    setPlaceholderText(tr("Double-click a module, instance or message to show its source."));
    connect(this, &QPlainTextEdit::blockCountChanged, this, [this] { updateLineNumberAreaWidth(); });
    connect(this, &QPlainTextEdit::updateRequest, this, &SourceViewer::updateLineNumberArea);
    updateLineNumberAreaWidth();
}

bool SourceViewer::loadFile(const QString& file) {
    const auto path = fromUtf8(file.toStdString());
    const bool newFile = file != currentFile_;
#if defined(__APPLE__)
    const auto stamp = sourceStamp(path);
    if (!stamp)
        return false;
    if (!newFile && displayedStamp_ == stamp)
        return true;

    const auto bytes = readSourceBytes(path);
    if (!bytes)
        return false;
    const bool canCache = canCacheSourceStamp(path, *stamp);
    const auto byteDigest = canCache ? QByteArray{} : sourceDigest(*bytes);
    if (!newFile && !byteDigest.isEmpty() && byteDigest == displayedByteDigest_)
        return sourceStamp(path) == stamp;

    const auto decoded = decodeSourceText(*bytes);
    // Cache only a read whose file revision stayed stable.
    if (sourceStamp(path) != stamp)
        return false;
    displayedStamp_ = canCache ? stamp : std::nullopt;
    displayedByteDigest_ = byteDigest;
#else
    const auto source = readSourceText(path);
    if (!source)
        return false;
    const auto& decoded = *source;
#endif
    auto digest = sourceDigest(decoded.utf8);
    if (newFile || digest != textDigest_) {
        QString text = QString::fromStdString(decoded.utf8);
        text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        setPlainText(text);
        textDigest_ = std::move(digest);
        highlightedLine_ = 0;
        setExtraSelections({});
    }
    if (newFile) {
        currentFile_ = file;
        emit fileChanged(file);
    }
    return true;
}

bool SourceViewer::showLocation(const QString& file, int line) {
    if (file.isEmpty())
        return false;
#if defined(__APPLE__)
    if (!loadFile(file)) {
        if (currentFile_.isEmpty())
            showUnavailable(file);
        emit sourceUnavailable(file);
        return false;
    }
#else
    if (file != currentFile_ && !loadFile(file)) {
        showUnavailable(file);
        return false;
    }
#endif
    highlightLocation(line);
#if defined(__APPLE__)
    rememberLocation();
#endif
    return true;
}

void SourceViewer::highlightLocation(int line) {
    highlightedLine_ = 0;
    QList<QTextEdit::ExtraSelection> selections;
    if (line > 0 && line <= blockCount()) {
        QTextBlock block = document()->findBlockByNumber(line - 1);
        QTextCursor cursor(block);
        setTextCursor(cursor);
        centerCursor();

        QTextEdit::ExtraSelection sel;
        sel.format.setBackground(palette().highlight().color().lighter(160));
        sel.format.setProperty(QTextFormat::FullWidthSelection, true);
        sel.cursor = cursor;
        selections.append(sel);
        highlightedLine_ = line;
    }
    setExtraSelections(selections);
}

void SourceViewer::refreshCurrentFile() {
    const auto file = currentFile_;
    if (file.isEmpty())
        return;
    const int row = verticalScrollBar()->value();
    const int column = horizontalScrollBar()->value();
    if (loadFile(file)) {
        verticalScrollBar()->setValue(row);
        horizontalScrollBar()->setValue(column);
    }
    else {
        showUnavailable(file);
    }
}

void SourceViewer::clearLocation() {
#if defined(__APPLE__)
    history_.clear();
    historyIndex_ = -1;
    emit historyChanged();
#endif
    clearSource();
}

void SourceViewer::showUnavailable(const QString& file) {
    clearSource();
    setPlainText(tr("Cannot open %1").arg(file));
}

void SourceViewer::clearSource() {
    currentFile_.clear();
    textDigest_.clear();
#if defined(__APPLE__)
    displayedStamp_.reset();
    displayedByteDigest_.clear();
#endif
    highlightedLine_ = 0;
    clear();
    setExtraSelections({});
    emit fileChanged(currentFile_);
}

#if defined(__APPLE__)
void SourceViewer::rememberLocation() {
    const HistoryLocation location{currentFile_, textDigest_, highlightedLine_};
    if (historyIndex_ >= 0 && history_.at(historyIndex_) == location)
        return;
    history_.resize(historyIndex_ + 1);
    history_.append(location);
    if (history_.size() > kSourceHistoryLimit)
        history_.removeFirst();
    historyIndex_ = history_.size() - 1;
    emit historyChanged();
}

void SourceViewer::goBack() {
    navigateHistory(-1);
}

void SourceViewer::goForward() {
    navigateHistory(1);
}

void SourceViewer::navigateHistory(qsizetype step) {
    auto target = historyIndex_ + step;
    while (target >= 0 && target < history_.size()) {
        const auto entry = history_.at(target);
        if (loadFile(entry.file)) {
            const bool matches = entry.digest == textDigest_;
            highlightLocation(matches ? entry.line : 0);
            historyIndex_ = target;
            if (!matches && entry.line > 0)
                emit sourceAnchorChanged(entry.file);
            break;
        }
        history_.removeAt(target);
        if (target < historyIndex_) {
            --historyIndex_;
            --target;
        }
        emit sourceUnavailable(entry.file);
    }
    emit historyChanged();
}
#endif

bool SourceViewer::findText(const QString& text, QTextDocument::FindFlags flags) {
    if (currentFile_.isEmpty() || text.isEmpty())
        return false;
    auto match = document()->find(text, textCursor(), flags);
    if (match.isNull()) {
        const int edge = flags.testFlag(QTextDocument::FindBackward) ? document()->characterCount() - 1 : 0;
        match = document()->find(text, edge, flags);
    }
    if (match.isNull())
        return false;
    setTextCursor(match);
    centerCursor();
    return true;
}

int SourceViewer::lineNumberAreaWidth() const {
    int digits = 1;
    for (int max = std::max(1, blockCount()); max >= 10; max /= 10)
        ++digits;
    return 8 + fontMetrics().horizontalAdvance(QLatin1Char('9')) * digits;
}

void SourceViewer::updateLineNumberAreaWidth() {
    setViewportMargins(lineNumberAreaWidth(), 0, 0, 0);
}

void SourceViewer::updateLineNumberArea(const QRect& rect, int dy) {
    if (dy != 0)
        lineNumberArea_->scroll(0, dy);
    else
        lineNumberArea_->update(0, rect.y(), lineNumberArea_->width(), rect.height());
    if (rect.contains(viewport()->rect()))
        updateLineNumberAreaWidth();
}

void SourceViewer::resizeEvent(QResizeEvent* event) {
    QPlainTextEdit::resizeEvent(event);
    const QRect cr = contentsRect();
    lineNumberArea_->setGeometry(QRect(cr.left(), cr.top(), lineNumberAreaWidth(), cr.height()));
}

void SourceViewer::paintLineNumbers(QPaintEvent* event) {
    QPainter painter(lineNumberArea_);
    painter.fillRect(event->rect(), palette().alternateBase());
    painter.setPen(palette().placeholderText().color());

    QTextBlock block = firstVisibleBlock();
    int number = block.blockNumber();
    int top = qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
    int bottom = top + qRound(blockBoundingRect(block).height());
    while (block.isValid() && top <= event->rect().bottom()) {
        if (block.isVisible() && bottom >= event->rect().top()) {
            painter.drawText(0, top, lineNumberArea_->width() - 4, fontMetrics().height(),
                             Qt::AlignRight, QString::number(number + 1));
        }
        block = block.next();
        top = bottom;
        bottom = top + qRound(blockBoundingRect(block).height());
        ++number;
    }
}

} // namespace opencdc::gui
