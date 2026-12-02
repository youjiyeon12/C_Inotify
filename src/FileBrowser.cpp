#include "FileBrowser.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QHeaderView>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QSet>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>

#include "LiveFeed.h"

namespace {
enum Roles { PathRole = Qt::UserRole, IsDirRole, IsUpRole };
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
    lay->addWidget(tree_);
    connect(tree_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* it) {
        if (!it || !(it->flags() & Qt::ItemIsEnabled)) return;
        QString path = it->data(0, PathRole).toString();
        if (it->data(0, IsDirRole).toBool()) emit folderActivated(path);
        else emit fileActivated(path);
    });
    // 마우스 뒤로 버튼(엄지 버튼)도 상위 폴더로
    tree_->viewport()->installEventFilter(this);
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
    QString keep = tree_->currentItem() ? tree_->currentItem()->data(0, PathRole).toString() : QString();
    int scroll = tree_->verticalScrollBar()->value();
    fill();
    for (int i = 0; i < tree_->topLevelItemCount(); ++i)
        if (tree_->topLevelItem(i)->data(0, PathRole).toString() == keep) tree_->setCurrentItem(tree_->topLevelItem(i));
    tree_->verticalScrollBar()->setValue(scroll);
}

void FileBrowser::fill() {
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
        if (!rel.isEmpty()) {
            char st = changes_.value(isDir ? rel + '/' : rel, 0);
            if (st == 'A') text = "새로 생김", color = QColor("#2E8A4E");
            else if (st == 'M') text = "고쳐짐", color = QColor("#C26A12");
            else if (isDir && dirtyDirs.contains(rel)) text = "안에 바뀐 것", color = QColor("#8A7A6E");
        }
        it->setText(ColMark, text);
        it->setForeground(ColMark, color);
        QFont f = tree_->font();
        f.setBold(!text.isEmpty() && text != "안에 바뀐 것");
        it->setFont(ColName, f);
    }
}
