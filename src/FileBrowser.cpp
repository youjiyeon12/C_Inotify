#include "FileBrowser.h"

#include <QAbstractItemDelegate>
#include <QAction>
#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHeaderView>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollBar>
#include <QSet>
#include <QTimer>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <filesystem>

#include "LiveFeed.h"

namespace fs = std::filesystem;

namespace {
enum Roles { PathRole = Qt::UserRole, IsDirRole, IsUpRole, MarkRole };

// 리눅스 파일 관리자(Nautilus 등)와 같은 클립보드 형식: 첫 줄 "copy"/"cut", 그 뒤로 file:// 주소
const char* const kCopiedFiles = "x-special/gnome-copied-files";

bool isEntry(const QTreeWidgetItem* it) {
    return it && (it->flags() & Qt::ItemIsEnabled) && !it->data(0, IsUpRole).toBool();
}

// 같은 이름이 있으면 "이름 (2).txt", "이름 (3).txt" … (윈도우 탐색기의 "복사본"과 같은 역할)
QString uniqueName(const QString& dir, const QString& name, bool isDir) {
    if (!QFileInfo::exists(QDir(dir).filePath(name))) return name;
    int dot = isDir ? -1 : name.lastIndexOf('.');
    if (dot <= 0) dot = name.size();  // 확장자 없음 · ".bashrc" 같은 숨김 파일
    const QString base = name.left(dot), ext = name.mid(dot);
    for (int n = 2;; ++n) {
        QString cand = QString("%1 (%2)%3").arg(base).arg(n).arg(ext);
        if (!QFileInfo::exists(QDir(dir).filePath(cand))) return cand;
    }
}

std::string native(const QString& p) { return QFile::encodeName(p).toStdString(); }

// 하위까지 통째로 복사 (바로가기는 바로가기 그대로)
bool copyEntry(const QString& src, const QString& dst) {
    std::error_code ec;
    fs::copy(native(src), native(dst), fs::copy_options::recursive | fs::copy_options::copy_symlinks, ec);
    return !ec;
}

// 옮기기: 같은 드라이브면 이름만 바꾸고, 다른 드라이브(/mnt/c 등)면 복사한 뒤 원본을 지운다
bool moveEntry(const QString& src, const QString& dst) {
    std::error_code ec;
    fs::rename(native(src), native(dst), ec);
    if (!ec) return true;
    // 다른 드라이브라서 못 옮긴 경우만 복사로 대신한다. 권한 없음 등 다른 이유면 원본을 건드리지 않고 실패
    if (ec != std::errc::cross_device_link) return false;
    if (!copyEntry(src, dst)) {
        fs::remove_all(native(dst), ec);  // 복사하다 만 것은 치운다 (원본은 그대로)
        return false;
    }
    fs::remove_all(native(src), ec);
    return !ec;
}

bool ask(QWidget* parent, const QString& title, const QString& text, const QString& yes, bool danger = false) {
    QMessageBox m(danger ? QMessageBox::Warning : QMessageBox::Question, title, text, QMessageBox::NoButton, parent);
    auto* ok = m.addButton(yes, QMessageBox::AcceptRole);
    auto* no = m.addButton("취소", QMessageBox::RejectRole);
    m.setDefaultButton(danger ? no : ok);
    m.exec();
    return m.clickedButton() == ok;
}
enum Cols { ColName, ColSize, ColTime, ColMark };

// 폴더 · 파일 아이콘 (같은 굵기의 선으로 직접 그림)
QIcon entryIcon(bool dir) {
    QPixmap pm(36, 36);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    if (dir) {
        QPainterPath path;
        path.moveTo(4, 9);
        path.lineTo(14, 9);
        path.lineTo(17, 12);
        path.lineTo(32, 12);
        path.lineTo(32, 29);
        path.lineTo(4, 29);
        path.closeSubpath();
        p.setPen(QPen(QColor("#D9A441"), 2.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(QColor("#FCE7B8"));
        p.drawPath(path);
    } else {
        QPainterPath path;
        path.moveTo(9, 4);
        path.lineTo(22, 4);
        path.lineTo(29, 11);
        path.lineTo(29, 32);
        path.lineTo(9, 32);
        path.closeSubpath();
        p.setPen(QPen(QColor("#A8998C"), 2.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::white);
        p.drawPath(path);
        p.drawLine(QPointF(22, 4), QPointF(22, 11));
        p.drawLine(QPointF(22, 11), QPointF(29, 11));
    }
    return QIcon(pm);
}

// 이름순 정렬을 "폴더 먼저"로 고정한다 (머리글을 눌러 정렬해도 폴더는 위)
class Item : public QTreeWidgetItem {
public:
    using QTreeWidgetItem::QTreeWidgetItem;
    bool operator<(const QTreeWidgetItem& o) const override {
        bool asc = treeWidget()->header()->sortIndicatorOrder() == Qt::AscendingOrder;
        bool ua = data(0, IsUpRole).toBool(), ub = o.data(0, IsUpRole).toBool();
        if (ua != ub) return asc ? ua : ub;  // ".." (상위 폴더)는 어떻게 정렬해도 맨 위
        bool a = data(0, IsDirRole).toBool(), b = o.data(0, IsDirRole).toBool();
        if (a != b) return asc ? a : b;
        int col = treeWidget()->sortColumn();
        if (col == ColSize || col == ColTime) {
            auto x = data(col, Qt::UserRole + 10).toLongLong(), y = o.data(col, Qt::UserRole + 10).toLongLong();
            if (x != y) return x < y;
        }
        return text(ColName).compare(o.text(ColName), Qt::CaseInsensitive) < 0;
    }
};
}  // namespace

FileBrowser::FileBrowser(QWidget* parent) : QWidget(parent) {
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    tree_ = new QTreeWidget;
    tree_->setColumnCount(4);
    tree_->setHeaderLabels({"이름", "크기", "수정한 시각", "기준 이후"});
    tree_->setRootIsDecorated(false);
    tree_->setUniformRowHeights(true);
    tree_->setIconSize(QSize(18, 18));
    tree_->setAlternatingRowColors(false);
    tree_->setSortingEnabled(true);
    tree_->sortByColumn(ColName, Qt::AscendingOrder);
    tree_->setAccessibleName("폴더 안 파일 목록");
    tree_->header()->setStretchLastSection(false);
    tree_->header()->setSectionResizeMode(ColName, QHeaderView::Stretch);
    tree_->header()->setSectionResizeMode(ColSize, QHeaderView::ResizeToContents);
    tree_->header()->setSectionResizeMode(ColTime, QHeaderView::ResizeToContents);
    tree_->header()->setSectionResizeMode(ColMark, QHeaderView::ResizeToContents);
    tree_->setSelectionMode(QAbstractItemView::ExtendedSelection);  // Ctrl · Shift로 여러 개 고르기
    tree_->setEditTriggers(QAbstractItemView::NoEditTriggers);      // 이름 고치기는 F2 · 메뉴로만
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    lay->addWidget(tree_);
    connect(tree_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* it) {
        if (!it || !(it->flags() & Qt::ItemIsEnabled) || it == renaming_) return;
        QString path = it->data(0, PathRole).toString();
        if (it->data(0, IsDirRole).toBool()) emit folderActivated(path);
        else emit fileActivated(path);
    });
    connect(tree_, &QWidget::customContextMenuRequested, this, &FileBrowser::showMenu);
    connect(tree_, &QTreeWidget::itemChanged, this, &FileBrowser::finishRename);
    connect(tree_->itemDelegate(), &QAbstractItemDelegate::closeEditor, this, [this] {
        if (auto* it = renaming_) {
            renaming_ = nullptr;  // 먼저 비워야 아래 setFlags가 부르는 itemChanged가 무시된다
            it->setFlags(it->flags() & ~Qt::ItemIsEditable);
        }
        if (refreshLater_) QTimer::singleShot(0, this, &FileBrowser::refresh);
    });

    // 단축키: 목록에 초점이 있을 때만 (검색창 · 경로 상자의 Ctrl+C 등은 그대로)
    auto action = [this](const QString& text, const QKeySequence& key, auto fn) {
        auto* a = new QAction(text, this);
        if (!key.isEmpty()) {
            a->setShortcut(key);
            a->setShortcutContext(Qt::WidgetShortcut);
            a->setShortcutVisibleInContextMenu(true);
            tree_->addAction(a);
        }
        connect(a, &QAction::triggered, this, fn);
        return a;
    };
    actOpen_ = action("열기", {}, [this] {
        if (auto* it = tree_->currentItem(); isEntry(it)) emit tree_->itemActivated(it, 0);
    });
    actCut_ = action("잘라내기", QKeySequence::Cut, [this] { copySelection(true); });
    actCopy_ = action("복사", QKeySequence::Copy, [this] { copySelection(false); });
    actPaste_ = action("붙여넣기", QKeySequence::Paste, [this] { paste(); });
    actRename_ = action("이름 바꾸기", QKeySequence(Qt::Key_F2), [this] { startRename(); });
    actTrash_ = action("휴지통으로 보내기", QKeySequence::Delete, [this] { trashSelection(); });
    actCopyPath_ = action("경로 복사", QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_C), [this] {
        QStringList p = selectedPaths();
        copyPathText(p.isEmpty() ? QStringList{folder_} : p);
    });
    actNewFolder_ = action("새 폴더", QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_N), [this] { createNew(true); });
    actNewFile_ = action("새 텍스트 파일", {}, [this] { createNew(false); });

    // 마우스 뒤로 버튼(엄지 버튼)도 상위 폴더로
    tree_->viewport()->installEventFilter(this);
}

// ---------------- 우클릭 메뉴 · 파일 다루기 ----------------

void FileBrowser::showMenu(const QPoint& pos) {
    if (folder_.isEmpty() || renaming_) return;
    QTreeWidgetItem* hit = tree_->itemAt(pos);
    if (!isEntry(hit)) {  // 빈 곳 · ".." → 지금 폴더에 대한 메뉴
        tree_->clearSelection();
        hit = nullptr;
    } else if (!hit->isSelected()) {
        tree_->setCurrentItem(hit);  // 고른 것 밖을 눌렀으면 그것만 고른다
    }
    const QStringList paths = selectedPaths();
    const QMimeData* clip = QGuiApplication::clipboard()->mimeData();
    const bool canPaste = clip && (clip->hasFormat(kCopiedFiles) || clip->hasUrls());
    actPaste_->setEnabled(canPaste);

    QMenu menu(this);
    if (hit) {
        const bool one = paths.size() == 1, dir = one && hit->data(0, IsDirRole).toBool();
        if (one) {
            actOpen_->setText(dir ? "열기" : "기본 프로그램으로 열기");
            menu.addAction(actOpen_);
            if (dir) {
                const QString p = paths.first();
                menu.addAction("이 폴더 감시하기", this, [this, p] { emit watchRequested(p); });
            }
            const char mark = char(hit->data(0, MarkRole).toInt());
            if (mark == 'A' || mark == 'M') {
                const QString p = paths.first();
                menu.addAction("바뀐 내용 보기", this, [this, p] { emit changesRequested(p); });
            }
            menu.addSeparator();
        }
        menu.addAction(actCut_);
        menu.addAction(actCopy_);
        menu.addSeparator();
        if (one) menu.addAction(actRename_);
        menu.addAction(actTrash_);
        menu.addSeparator();
        menu.addAction(actCopyPath_);
    } else {
        auto* create = menu.addMenu("새로 만들기");
        create->addAction(actNewFolder_);
        create->addAction(actNewFile_);
        menu.addSeparator();
        menu.addAction(actPaste_);
        menu.addSeparator();
        menu.addAction("새로고침", this, &FileBrowser::refresh);
        menu.addAction(actCopyPath_);
        const QString here = folder_;
        menu.addAction("이 폴더 감시하기", this, [this, here] { emit watchRequested(here); });
    }
    menu.exec(tree_->viewport()->mapToGlobal(pos));
}

QStringList FileBrowser::selectedPaths() const {
    QStringList out;
    for (auto* it : tree_->selectedItems())
        if (isEntry(it)) out << it->data(0, PathRole).toString();
    return out;
}

QTreeWidgetItem* FileBrowser::itemFor(const QString& absPath) const {
    for (int i = 0; i < tree_->topLevelItemCount(); ++i)
        if (tree_->topLevelItem(i)->data(0, PathRole).toString() == absPath) return tree_->topLevelItem(i);
    return nullptr;
}

void FileBrowser::selectPaths(const QStringList& paths) {
    tree_->clearSelection();
    QTreeWidgetItem* first = nullptr;
    for (const QString& p : paths)
        if (auto* it = itemFor(p)) {
            if (!first) first = it;
            it->setSelected(true);
        }
    if (first) {
        tree_->setCurrentItem(first, 0, QItemSelectionModel::NoUpdate);
        tree_->scrollToItem(first);
    }
}

void FileBrowser::copyPathText(const QStringList& paths) {
    if (paths.isEmpty()) return;
    QGuiApplication::clipboard()->setText(paths.join('\n'));
    emit message(paths.size() == 1 ? "경로를 복사했어" : QString("경로 %1개를 복사했어").arg(paths.size()));
}

void FileBrowser::copySelection(bool cut) {
    const QStringList paths = selectedPaths();
    if (paths.isEmpty()) return;
    QList<QUrl> urls;
    QByteArray special = cut ? "cut" : "copy";
    for (const QString& p : paths) {
        urls << QUrl::fromLocalFile(p);
        special += "\n" + QUrl::fromLocalFile(p).toEncoded();
    }
    auto* md = new QMimeData;
    md->setUrls(urls);
    md->setData(kCopiedFiles, special);
    md->setText(paths.join('\n'));  // 터미널 · 메모장에 붙이면 경로가 들어가게
    QGuiApplication::clipboard()->setMimeData(md);
    const QString what = paths.size() == 1 ? QFileInfo(paths.first()).fileName() : QString("%1개").arg(paths.size());
    emit message(what + (cut ? " 잘라 뒀어. 붙여넣을 곳에서 Ctrl+V" : " 복사해 뒀어"));
}

void FileBrowser::paste() {
    const QMimeData* md = QGuiApplication::clipboard()->mimeData();
    if (!md || folder_.isEmpty()) return;
    bool cut = false;
    QList<QUrl> urls;
    if (md->hasFormat(kCopiedFiles)) {
        QList<QByteArray> lines = md->data(kCopiedFiles).split('\n');
        if (!lines.isEmpty()) cut = lines.takeFirst().trimmed() == "cut";
        for (const QByteArray& l : lines)
            if (!l.trimmed().isEmpty()) urls << QUrl::fromEncoded(l.trimmed());
    } else {
        urls = md->urls();
    }

    QStringList done, failed;
    for (const QUrl& u : urls) {
        const QString src = QFileInfo(u.toLocalFile()).absoluteFilePath();
        QFileInfo fi(src);
        if (u.toLocalFile().isEmpty() || (!fi.exists() && !fi.isSymLink())) continue;
        // 바로가기를 거쳐 들어온 경로여도 잡히게 실제 경로끼리 비교한다 (자기 안으로 복사하면 끝없이 커진다)
        const QString realSrc = fi.canonicalFilePath(), realHere = QFileInfo(folder_).canonicalFilePath();
        if (fi.isDir() && !fi.isSymLink() && !realSrc.isEmpty() &&
            (realHere == realSrc || realHere.startsWith(realSrc + '/'))) {
            emit message("폴더를 자기 안으로는 넣을 수 없어");
            continue;
        }
        if (cut && fi.absolutePath() == folder_) continue;  // 같은 곳에 잘라 붙이기 = 아무 일 없음
        const QString dst = QDir(folder_).filePath(uniqueName(folder_, fi.fileName(), fi.isDir()));
        if (cut ? moveEntry(src, dst) : copyEntry(src, dst)) done << dst;
        else failed << fi.fileName();
    }
    if (cut && !done.isEmpty()) QGuiApplication::clipboard()->clear();  // 잘라낸 건 한 번만 붙인다
    refresh();
    selectPaths(done);
    if (!failed.isEmpty()) emit message(failed.first() + (failed.size() > 1 ? QString(" 외 %1개").arg(failed.size() - 1) : "") +
                                        " 못 " + (cut ? "옮겼어" : "붙여넣었어"));
    else if (!done.isEmpty()) emit message(QString("%1개 %2").arg(done.size()).arg(cut ? "옮겼어!" : "붙여넣었어!"));
}

void FileBrowser::trashSelection() {
    const QStringList paths = selectedPaths();
    if (paths.isEmpty()) return;
    const QString what =
        paths.size() == 1 ? "\"" + QFileInfo(paths.first()).fileName() + "\"을(를)" : QString("%1개 항목을").arg(paths.size());
    if (!ask(this, "휴지통으로 보내기", what + " 휴지통으로 보낼까요?", "휴지통으로")) return;
    QStringList failed;
    for (const QString& p : paths)
        if (!QFile::moveToTrash(p)) failed << p;
    // /mnt/c 같은 곳은 휴지통을 못 쓸 수 있다: 그때만 "완전히 지우기"를 따로 묻는다
    if (!failed.isEmpty() &&
        ask(this, "휴지통을 쓸 수 없어요",
            QString("%1개는 휴지통으로 보낼 수 없는 위치예요.\n완전히 지울까요? 되돌릴 수 없어요.").arg(failed.size()),
            "완전히 지우기", true)) {
        QStringList left;
        for (const QString& p : failed) {
            std::error_code ec;
            fs::remove_all(native(p), ec);
            if (ec) left << p;
        }
        failed = left;
    }
    refresh();
    const int gone = int(paths.size() - failed.size());
    if (gone > 0) emit message(QString("%1개 치웠어").arg(gone));
    else emit message("아무것도 안 지웠어");
}

void FileBrowser::createNew(bool dir) {
    if (folder_.isEmpty()) return;
    const QString name = uniqueName(folder_, dir ? "새 폴더" : "새 텍스트 파일.txt", dir);
    const QString path = QDir(folder_).filePath(name);
    bool ok;
    if (dir) {
        ok = QDir(folder_).mkdir(name);
    } else {
        QFile f(path);
        ok = f.open(QIODevice::WriteOnly | QIODevice::NewOnly);
    }
    if (!ok) {
        emit message("여기엔 만들 수 없어 (권한이 없나 봐)");
        return;
    }
    refresh();
    selectPaths({path});
    if (auto* it = itemFor(path)) tree_->setCurrentItem(it);
    startRename();  // 윈도우처럼 만들자마자 이름 고치기
}

void FileBrowser::startRename() {
    auto* it = tree_->currentItem();
    if (!isEntry(it) || renaming_) return;
    if (it->isHidden()) return;
    renaming_ = it;
    it->setFlags(it->flags() | Qt::ItemIsEditable);
    tree_->editItem(it, ColName);
}

void FileBrowser::finishRename(QTreeWidgetItem* it, int col) {
    if (it != renaming_ || col != ColName) return;
    const QString oldPath = it->data(0, PathRole).toString();
    const QString oldName = QFileInfo(oldPath).fileName();
    const QString name = it->text(ColName).trimmed();
    auto revert = [&] {
        QSignalBlocker b(tree_);
        it->setText(ColName, oldName);
    };
    if (name == oldName) return;
    if (name.isEmpty() || name == "." || name == ".." || name.contains('/')) {
        revert();
        emit message("그 이름은 쓸 수 없어 (/ 는 못 써)");
        return;
    }
    const QString newPath = QDir(folder_).filePath(name);
    if (QFileInfo::exists(newPath) || QFileInfo(newPath).isSymLink()) {  // 덮어쓰지 않는다 (리눅스는 대소문자가 다르면 다른 파일)
        revert();
        emit message("이미 같은 이름이 있어");
        return;
    }
    std::error_code ec;
    fs::rename(native(oldPath), native(newPath), ec);
    if (ec) {
        revert();
        emit message("이름을 못 바꿨어");
        return;
    }
    {
        QSignalBlocker b(tree_);
        it->setData(0, PathRole, newPath);
        it->setToolTip(ColName, newPath);
    }
    refreshLater_ = true;  // 편집기가 닫힌 뒤 목록을 다시 읽는다 (정렬 · 표시 갱신)
}

bool FileBrowser::eventFilter(QObject* obj, QEvent* e) {
    if (e->type() == QEvent::MouseButtonPress && static_cast<QMouseEvent*>(e)->button() == Qt::BackButton) {
        QDir d(folder_);
        if (!folder_.isEmpty() && folder_ != "/" && d.cdUp()) emit folderActivated(d.absolutePath());
        return true;
    }
    return QWidget::eventFilter(obj, e);
}

bool FileBrowser::setFolder(const QString& absPath) {
    QFileInfo fi(absPath);
    if (!fi.isDir() || !fi.isReadable()) return false;
    QString path = QDir(absPath).canonicalPath();
    bool same = path == folder_;
    folder_ = path;
    if (same) refresh();
    else {
        fill();
        tree_->scrollToTop();
    }
    return true;
}

void FileBrowser::refresh() {
    if (renaming_) {  // 이름을 고치는 중에 목록을 지우면 편집이 날아간다: 끝난 뒤에
        refreshLater_ = true;
        return;
    }
    refreshLater_ = false;
    const QStringList selected = selectedPaths();
    QString keep = tree_->currentItem() ? tree_->currentItem()->data(0, PathRole).toString() : QString();
    int scroll = tree_->verticalScrollBar()->value();
    fill();
    if (auto* it = itemFor(keep)) tree_->setCurrentItem(it, 0, QItemSelectionModel::NoUpdate);
    for (const QString& p : selected)  // 여러 개 고른 것도 그대로
        if (auto* it = itemFor(p)) it->setSelected(true);
    tree_->verticalScrollBar()->setValue(scroll);
}

void FileBrowser::fill() {
    renaming_ = nullptr;  // 다른 폴더로 가면 고치던 이름은 버린다
    tree_->setSortingEnabled(false);
    tree_->clear();
    QDir dir(folder_);
    const auto list = dir.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
    if (list.isEmpty()) {
        auto* it = new QTreeWidgetItem(tree_, {dir.exists() ? "빈 폴더" : "폴더를 열 수 없어요"});
        it->setFlags(Qt::NoItemFlags);
        it->setForeground(ColName, QColor("#8A7A6E"));
    }
    static const QIcon dirIcon = entryIcon(true), fileIcon = entryIcon(false);
    // 윈도우 탐색기처럼 맨 위에 ".." 줄: 두 번 누르면 상위 폴더로
    QDir parent(folder_);
    if (folder_ != "/" && parent.cdUp()) {
        auto* up = new Item(tree_);
        up->setText(ColName, "..");
        up->setIcon(ColName, dirIcon);
        up->setData(0, PathRole, parent.absolutePath());
        up->setData(0, IsDirRole, true);
        up->setData(0, IsUpRole, true);
        up->setToolTip(ColName, "상위 폴더로: " + parent.absolutePath());
    }
    for (const QFileInfo& fi : list) {
        bool isDir = fi.isDir();
        auto* it = new Item(tree_);
        it->setText(ColName, fi.fileName());
        it->setIcon(ColName, isDir ? dirIcon : fileIcon);
        it->setData(0, PathRole, fi.absoluteFilePath());
        it->setData(0, IsDirRole, isDir);
        it->setToolTip(ColName, fi.absoluteFilePath() + (fi.isSymLink() ? "\n→ " + fi.symLinkTarget() : QString()));
        if (!isDir) {
            it->setText(ColSize, QString::fromStdString(LiveFeed::readableSize(uint64_t(fi.size()))));
            it->setData(ColSize, Qt::UserRole + 10, fi.size());
            it->setTextAlignment(ColSize, Qt::AlignRight | Qt::AlignVCenter);
        }
        QDateTime t = fi.lastModified();
        it->setText(ColTime, t.date() == QDate::currentDate() ? t.toString("오늘 HH:mm") : t.toString("yyyy-MM-dd HH:mm"));
        it->setData(ColTime, Qt::UserRole + 10, t.toSecsSinceEpoch());
        it->setForeground(ColSize, QColor("#8A7A6E"));
        it->setForeground(ColTime, QColor("#8A7A6E"));
    }
    tree_->setSortingEnabled(true);
    applyMarks();
    applyFilter();
}

void FileBrowser::setFilter(const QString& text) {
    filter_ = text.trimmed();
    applyFilter();
}

void FileBrowser::applyFilter() {
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
        auto* it = tree_->topLevelItem(i);
        if (!(it->flags() & Qt::ItemIsEnabled) || it->data(0, IsUpRole).toBool()) continue;
        it->setHidden(!filter_.isEmpty() && !it->text(ColName).contains(filter_, Qt::CaseInsensitive));
    }
}

int FileBrowser::visibleCount() const {
    int n = 0;
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
        auto* it = tree_->topLevelItem(i);
        n += !it->isHidden() && (it->flags() & Qt::ItemIsEnabled) && !it->data(0, IsUpRole).toBool();
    }
    return n;
}

void FileBrowser::setMarks(const QString& root, const QHash<QString, char>& changes) {
    root_ = root;
    changes_ = changes;
    applyMarks();
}

QString FileBrowser::relOf(const QString& abs) const {
    if (root_.isEmpty()) return {};
    if (abs == root_) return QString("");
    if (!abs.startsWith(root_ + '/')) return {};
    return abs.mid(root_.size() + 1);
}

void FileBrowser::applyMarks() {
    // 폴더 안에 바뀐 것이 있으면 그 폴더에도 표시 (하위 폴더까지)
    QSet<QString> dirtyDirs;
    for (auto it = changes_.constBegin(); it != changes_.constEnd(); ++it) {
        QString p = it.key();
        if (p.endsWith('/')) p.chop(1);
        for (int slash = p.lastIndexOf('/'); slash > 0; slash = p.lastIndexOf('/', slash - 1))
            dirtyDirs.insert(p.left(slash));
    }
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
        auto* it = tree_->topLevelItem(i);
        if (!(it->flags() & Qt::ItemIsEnabled) || it->data(0, IsUpRole).toBool()) continue;
        QString rel =relOf(it->data(0, PathRole).toString());
        bool isDir = it->data(0, IsDirRole).toBool();
        QString text;
        QColor color;
        char st = 0;
        if (!rel.isEmpty()) {
            st = changes_.value(isDir ? rel + '/' : rel, 0);
            if (st == 'A') text = "새로 생김", color = QColor("#2E8A4E");
            else if (st == 'M') text = "고쳐짐", color = QColor("#C26A12");
            else if (isDir && dirtyDirs.contains(rel)) text = "안에 바뀐 것", color = QColor("#8A7A6E");
        }
        QSignalBlocker block(tree_);  // 표시만 바꾸는 것: 이름 고치기(itemChanged)로 오해하지 않게
        it->setData(0, MarkRole, int(st));
        it->setText(ColMark, text);
        it->setForeground(ColMark, color);
        QFont f = tree_->font();
        f.setBold(!text.isEmpty() && text != "안에 바뀐 것");
        it->setFont(ColName, f);
    }
}
