#include "MainWindow.h"

#include <QApplication>
#include <QButtonGroup>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QMessageBox>
#include <QFrame>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QPushButton>
#include <QScreen>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSocketNotifier>
#include <QSplitter>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTextBlockFormat>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextEdit>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>

#include "CharacterStage.h"
#include "FileBrowser.h"
#include "HardwarePanel.h"
#include "Log.h"
#include "OfficeText.h"

namespace {
// 이벤트 색은 캐릭터 · 배지 · diff에서 똑같이 쓴다
const QColor kKindColor[] = {QColor("#5BBF7A"), QColor("#F5A44A"), QColor("#EF6F6C"), QColor("#5B9BEB")};
const char* const kKindName[] = {"생성", "수정", "삭제", "이동"};
const QColor kInk("#3F322B");
const QColor kMuted("#8A7A6E");
const QColor kLine("#EFE6DD");
enum Roles { PathRole = Qt::UserRole, StatusRole, KindRole, PillRole, TimeRole, DetailRole, IdRole, SearchRole };

// 앱 전체(드롭다운 · 대화상자 · 툴팁 포함) 공통 스타일. 값은 이 목록만 쓴다:
//   글자 #3F322B / 흐린 글자 #8A7A6E / 테두리 #D9CCBF / 옅은 테두리 #E4D9CE / 배경 #FCF7F2
//   마우스 올림 #FFF4EA / 선택 #F1EAFE / 초점 #9B7BE0 / 모서리 10px / 높이 40px / 글자 14px
const char* kStyle = R"(
QWidget { color: #3F322B; font-size: 14px; }
QMainWindow, QWidget#root, QDialog, QMessageBox { background: #FCF7F2; }
QLabel { background: transparent; }
QLabel#muted { color: #8A7A6E; }

QPushButton { background: white; border: 1px solid #D9CCBF; border-radius: 10px; padding: 0 18px;
              min-height: 40px; max-height: 40px; }
QPushButton:hover { background: #FFF4EA; }
QPushButton:focus { border-color: #9B7BE0; }
QPushButton:disabled { color: #BDB3AA; background: #F6F1EA; }
QPushButton#watch { background: #5BBF7A; color: white; border: none; font-weight: 600; }
QPushButton#watch:hover { background: #4CAE6B; }
QPushButton#watch:checked { background: #EF6F6C; }
QPushButton#watch:checked:hover { background: #E25E5B; }
QPushButton#watch:disabled { background: #E3EFE6; color: #8FAE98; }
QPushButton#switchWatch { background: #8B6FD6; color: white; border: none; font-weight: 600; }
QPushButton#switchWatch:hover { background: #7A5CC7; }
QPushButton#segLeft, QPushButton#segMid, QPushButton#segRight { border-radius: 0; padding: 0 26px; font-weight: 600; color: #8A7A6E; }
QPushButton#segLeft { border-top-left-radius: 10px; border-bottom-left-radius: 10px; }
QPushButton#segMid { border-left: none; }
QPushButton#segRight { border-top-right-radius: 10px; border-bottom-right-radius: 10px; border-left: none; }
QPushButton#segLeft:checked, QPushButton#segMid:checked, QPushButton#segRight:checked { background: #F1EAFE; color: #3F322B; }

QFrame#pathField { background: white; border: 1px solid #E4D9CE; border-radius: 10px; min-height: 40px; max-height: 40px; }
QLabel#path { color: #3F322B; }

QLineEdit { background: white; border: 1px solid #D9CCBF; border-radius: 10px; padding: 0 10px; min-height: 38px; }
QLineEdit:focus { border-color: #9B7BE0; }

QComboBox { background: white; border: 1px solid #D9CCBF; border-radius: 10px; padding: 0 36px 0 12px; min-width: 120px;
            min-height: 40px; max-height: 40px; combobox-popup: 0; }
QComboBox:hover { background: #FFF4EA; }
QComboBox:focus { border-color: #9B7BE0; }
QComboBox::drop-down { border: none; width: 32px; }
QComboBox::down-arrow { image: none; }
QComboBoxPrivateContainer { background: white; border: 1px solid #D9CCBF; }
QComboBox QAbstractItemView { background: white; border: none; padding: 4px; outline: 0; }
QComboBox QAbstractItemView::item { min-height: 36px; padding: 0 10px; border-radius: 6px; }
QComboBox QAbstractItemView::item:hover { background: #FFF4EA; }
QComboBox QAbstractItemView::item:selected { background: #F1EAFE; color: #3F322B; font-weight: 700; }

QListWidget, QTextEdit, QListView, QTreeView, QTableView {
    background: white; border: 1px solid #E4D9CE; border-radius: 10px; padding: 2px; outline: 0;
    selection-background-color: #F1EAFE; selection-color: #3F322B; }
QListWidget:focus, QListView:focus, QTreeView:focus, QTableView:focus { border-color: #9B7BE0; }
QTreeView::item, QListView::item { min-height: 30px; }
QTreeView::item:hover, QListView::item:hover { background: #FFF4EA; }
QHeaderView::section { background: #FCF7F2; color: #8A7A6E; border: none; border-bottom: 1px solid #E4D9CE;
                       padding: 6px 10px; font-weight: 600; }

QScrollBar:vertical { background: transparent; width: 12px; margin: 4px 2px; }
QScrollBar:horizontal { background: transparent; height: 12px; margin: 2px 4px; }
QScrollBar::handle { background: #D9CCBF; border-radius: 4px; min-height: 32px; min-width: 32px; }
QScrollBar::handle:hover { background: #BFAE9E; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: none; }

QMenu { background: white; border: 1px solid #D9CCBF; padding: 4px; }
QMenu::item { padding: 8px 18px; border-radius: 6px; }
QMenu::item:selected { background: #FFF4EA; }
QMenu::separator { height: 1px; background: #E4D9CE; margin: 4px 8px; }
QToolTip { background: #3F322B; color: white; border: none; padding: 6px 10px; }
QSplitter::handle { background: transparent; width: 10px; }

QFrame#sidebar { background: white; border: 1px solid #E4D9CE; border-radius: 14px; }
QLabel#sideTitle { color: #8A7A6E; font-weight: 600; padding: 4px 6px 0 6px; }
QListWidget#quick { border: none; background: transparent; padding: 0; }
QListWidget#quick::item { min-height: 36px; padding: 0 8px; border-radius: 8px; }
QListWidget#quick::item:hover { background: #FFF4EA; }
QListWidget#quick::item:selected { background: #F1EAFE; color: #3F322B; font-weight: 700; }
QLabel#rootInfo { color: #3F322B; background: #FCF7F2; border-radius: 8px; padding: 8px; }
QLineEdit#search { padding-left: 12px; min-height: 38px; max-height: 38px; }
QLineEdit#pathEdit { min-height: 38px; max-height: 38px; }
)";

// 아이콘은 글리프 문자 대신 같은 굵기의 선으로 직접 그린다
enum class Glyph { Folder, Play, Stop, Up, Refresh };
QIcon glyph(Glyph g, const QColor& c) {
    QPixmap pm(36, 36);  // 2배로 그려 18px로 표시
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(c, 3.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    if (g == Glyph::Folder) {
        QPainterPath path;
        path.moveTo(5, 10);
        path.lineTo(14, 10);
        path.lineTo(17, 13);
        path.lineTo(31, 13);
        path.lineTo(31, 28);
        path.lineTo(5, 28);
        path.closeSubpath();
        p.drawPath(path);
    } else if (g == Glyph::Up) {
        p.drawLine(QPointF(18, 29), QPointF(18, 8));
        QPolygonF v;
        v << QPointF(9, 16) << QPointF(18, 7) << QPointF(27, 16);
        p.drawPolyline(v);
    } else if (g == Glyph::Refresh) {
        p.drawArc(QRectF(8, 8, 20, 20), 60 * 16, 290 * 16);
        QPolygonF head;
        head << QPointF(23, 5) << QPointF(28.5, 10.5) << QPointF(21.5, 12.5);
        p.setBrush(c);
        p.drawPolygon(head);
    } else if (g == Glyph::Play) {
        QPolygonF tri;
        tri << QPointF(11, 8) << QPointF(28, 18) << QPointF(11, 28);
        p.setBrush(c);
        p.drawPolygon(tri);
    } else {
        p.setBrush(c);
        p.drawRoundedRect(QRectF(10, 10, 16, 16), 3, 3);
    }
    return QIcon(pm);
}

QIcon dotIcon(const QColor& c) {
    QPixmap pm(20, 20);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.drawEllipse(QRectF(2, 2, 16, 16));
    return QIcon(pm);
}

// 오른쪽에 ▾를 직접 그리는 콤보박스 (스타일시트를 쓰면 기본 화살표가 사라져서)
class ArrowCombo : public QComboBox {
public:
    using QComboBox::QComboBox;

protected:
    void paintEvent(QPaintEvent* e) override {
        QComboBox::paintEvent(e);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(isEnabled() ? kMuted : QColor("#C9BFB6"), 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPointF c(width() - 20, height() / 2.0 + 1);
        QPolygonF v;
        v << c + QPointF(-5, -3) << c + QPointF(0, 2) << c + QPointF(5, -3);
        p.drawPolyline(v);
    }
};

// 목록 한 줄: [색 알약] 시간 경로 + 아래 구분선 (참고 시안 모양)
class RowDelegate : public QStyledItemDelegate {
public:
    // pillWidth: 알약 폭을 고정해 뒤 글자 줄이 맞게
    RowDelegate(int pillWidth, QObject* parent) : QStyledItemDelegate(parent), pillWidth_(pillWidth) {}
    QSize sizeHint(const QStyleOptionViewItem& opt, const QModelIndex& idx) const override {
        if (idx.data(PillRole).toString().isEmpty()) return QStyledItemDelegate::sizeHint(opt, idx);
        return {opt.rect.width(), idx.data(DetailRole).toString().isEmpty() ? 54 : 66};
    }
    void paint(QPainter* p, const QStyleOptionViewItem& opt, const QModelIndex& idx) const override {
        QString pill = idx.data(PillRole).toString();
        if (pill.isEmpty()) return QStyledItemDelegate::paint(p, opt, idx);  // 빈 목록 안내
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        QRect r = opt.rect;
        if (opt.state & QStyle::State_Selected) p->fillRect(r, QColor("#F1EAFE"));
        else if (opt.state & QStyle::State_MouseOver) p->fillRect(r, QColor("#FFF4EA"));
        if (idx.row() + 1 < idx.model()->rowCount()) {
            p->setPen(kLine);
            p->drawLine(r.bottomLeft(), r.bottomRight());
        }
        QColor c = kKindColor[idx.data(KindRole).toInt()];
        QFont f = opt.font;
        f.setBold(true);
        p->setFont(f);
        QRectF pr(r.left() + 18, r.center().y() - 14, pillWidth_, 28);
        QColor bg = c;
        bg.setAlpha(50);
        p->setPen(Qt::NoPen);
        p->setBrush(bg);
        p->drawRoundedRect(pr, 14, 14);
        p->setPen(c.darker(150));
        p->drawText(pr, Qt::AlignCenter, pill);

        f.setBold(false);
        p->setFont(f);
        p->setPen(kInk);
        int x = int(pr.right()) + 24;
        QString time = idx.data(TimeRole).toString();
        if (!time.isEmpty()) {
            p->drawText(QRect(x, r.top(), 90, r.height()), Qt::AlignVCenter, time);
            x += 110;
        }
        QString text = QFontMetrics(f).elidedText(idx.data(Qt::DisplayRole).toString(), Qt::ElideMiddle, r.right() - x - 12);
        QString detail = idx.data(DetailRole).toString();
        if (detail.isEmpty()) {
            p->drawText(QRect(x, r.top(), r.right() - x, r.height()), Qt::AlignVCenter, text);
        } else {  // 두 줄: 경로 / 무엇이 바뀌었는지 (크기 · 줄 수 · 바뀐 글자)
            p->drawText(QRect(x, r.top() + 8, r.right() - x, 24), Qt::AlignVCenter, text);
            QFont small = f;  // 스타일시트가 글자 크기를 px로 정해서 pointSize가 -1일 수 있다
            if (f.pixelSize() > 0) small.setPixelSize(std::max(10, int(f.pixelSize() * 0.86)));
            else small.setPointSizeF(f.pointSizeF() * 0.86);
            p->setFont(small);
            p->setPen(kMuted);
            p->drawText(QRect(x, r.top() + 33, r.right() - x - 12, 22), Qt::AlignVCenter,
                        QFontMetrics(small).elidedText(detail, Qt::ElideRight, r.right() - x - 12));
        }
        p->restore();
    }

private:
    int pillWidth_;
};

QString q(const std::string& s) { return QString::fromStdString(s); }
std::string toStd(const QString& s) { return s.toStdString(); }

int statusKind(char s) { return s == 'A' ? 0 : s == 'M' ? 1 : 2; }
QString statusText(char s) { return s == 'A' ? "새로 생김" : s == 'M' ? "고쳐짐" : "사라짐"; }

QString shortName(const std::string& rel) {
    QString r = q(rel);
    if (r.endsWith('/')) r.chop(1);
    return r.section('/', -1);
}

void warn(QWidget* parent, const QString& title, const QString& text) {
    QMessageBox m(QMessageBox::Warning, title, text, QMessageBox::Ok, parent);
    m.button(QMessageBox::Ok)->setText("확인");
    m.exec();
}

bool isPlaceholder(const QListWidgetItem* it) { return !it || it->flags() == Qt::NoItemFlags; }

void setPlaceholder(QListWidget* list, const QString& text) {
    list->clear();
    auto* it = new QListWidgetItem(text);
    it->setFlags(Qt::NoItemFlags);
    it->setForeground(kMuted);
    it->setTextAlignment(Qt::AlignCenter);
    it->setSizeHint(QSize(0, 60));
    list->addItem(it);
}

QListWidget* makeList(const QString& name, int pillWidth) {
    auto* l = new QListWidget;
    l->setItemDelegate(new RowDelegate(pillWidth, l));
    l->setMouseTracking(true);
    l->setAccessibleName(name);
    return l;
}

void showNote(QTextEdit* view, const QString& text) {
    view->setHtml("<p style='color:#8A7A6E; margin:18px'>" + text.toHtmlEscaped() + "</p>");
}

// 같은 폴더 안에서 이름만 바뀐 이동인지 (inotify에는 둘 다 MOVED_FROM/TO 한 쌍으로 온다)
bool isRename(const FsEvent& e) {
    auto parent = [](const std::string& p) {
        auto slash = p.rfind('/');
        return slash == std::string::npos ? std::string() : p.substr(0, slash);
    };
    return e.kind == EventKind::Moved && parent(e.fromPath) == parent(e.path);
}

QString bubbleFor(const FsEvent& e) {
    QString name = (e.isDir ? "폴더 " : "") + shortName(e.path);
    switch (e.kind) {
        case EventKind::Created: return name + " 새로 생겼어!";
        case EventKind::Modified: return name + " 고쳐졌어!";
        case EventKind::Deleted: return name + " 사라졌어…";
        case EventKind::Moved:
            return shortName(e.fromPath) + " → " + shortName(e.path) + (isRename(e) ? " 이름 바꿨어!" : " 이사 완료!");
        default: return "";
    }
}
}  // namespace

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent), watcher_([this](const std::string& rel) { return tracker_.isIgnored(rel); }) {
    setWindowTitle("부엉이 파일 지킴이");
    // 기본 1320×920, 화면이 더 작으면 화면 안에 들어오게 줄인다 (위쪽 버튼 줄이 잘리지 않게)
    QSize want(1320, 920);
    if (QScreen* s = QGuiApplication::primaryScreen()) want = want.boundedTo(s->availableGeometry().size() * 0.92);
    resize(want);
    qApp->setStyleSheet(kStyle);  // 드롭다운 · 대화상자 · 툴팁까지 같은 스타일

    auto* root = new QWidget;
    root->setObjectName("root");
    auto* lay = new QVBoxLayout(root);
    lay->setContentsMargins(20, 16, 20, 18);
    lay->setSpacing(12);
    lay->addWidget(buildHeader());

    auto* body = new QHBoxLayout;
    body->setSpacing(14);
    body->addWidget(buildSidebar());
    auto* main = new QVBoxLayout;
    main->setSpacing(12);
    // 위: 캐릭터 무대 + 하드웨어 패널
    auto* top = new QHBoxLayout;
    top->setSpacing(14);
    stage_ = new CharacterStage;
    hardware_ = new HardwarePanel;
    hardware_->setFixedWidth(300);
    top->addWidget(stage_, 1);
    top->addWidget(hardware_);
    main->addLayout(top);
    main->addWidget(buildBar());

    // 페이지 1: 탐색기
    browser_ = new FileBrowser;
    connect(browser_, &FileBrowser::folderActivated, this, &MainWindow::navigate);
    connect(browser_, &FileBrowser::fileActivated, this, &MainWindow::openFile);
    // 탐색기 우클릭 메뉴
    connect(browser_, &FileBrowser::message, this, [this](const QString& t) { stage_->say(t); });
    connect(browser_, &FileBrowser::watchRequested, this, [this](const QString& path) {
        const QString canon = QDir(path).canonicalPath();
        if (canon.isEmpty()) return;
        const bool wasOpen = tracker_.isOpen();
        if (canon != browser_->folder()) navigate(canon);  // 그 폴더로 들어가서 (처음이면 여기서 감시 시작)
        if (browser_->folder() != canon || (!wasOpen && tracker_.isOpen())) return;
        watchHere(canon);
    });
    connect(browser_, &FileBrowser::changesRequested, this, [this](const QString& abs) {
        if (!insideRoot(abs)) return;
        const QString root = q(tracker_.root());
        const QString rel = abs.mid(root == "/" ? 1 : root.size() + 1);
        for (int i = 0; i < changes_->count(); ++i) {
            const QString p = changes_->item(i)->data(PathRole).toString();
            if (p == rel || p == rel + '/') {
                changes_->setCurrentRow(i);
                showPage(PageChanges);
                return;
            }
        }
    });
    // 페이지 2: 실시간 목록
    events_ = makeList("실시간 이벤트 목록", 84);  // "이름 변경"이 들어가는 폭
    // 페이지 3: 바뀐 파일 + 바뀐 줄
    changes_ = makeList("바뀐 파일 목록", 96);
    connect(changes_, &QListWidget::currentRowChanged, this, &MainWindow::showChangeDiff);
    diffView_ = new QTextEdit;
    diffView_->setReadOnly(true);
    diffView_->setLineWrapMode(QTextEdit::NoWrap);
    diffView_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    diffView_->setAccessibleName("바뀐 줄 보기");
    auto* split = new QSplitter;
    split->addWidget(changes_);
    split->addWidget(diffView_);
    split->setStretchFactor(1, 2);
    split->setSizes({380, 620});

    pages_ = new QStackedWidget;
    pages_->addWidget(browser_);
    pages_->addWidget(events_);
    pages_->addWidget(split);
    main->addWidget(pages_, 1);
    body->addLayout(main, 1);
    lay->addLayout(body, 1);
    setCentralWidget(root);

    statusTimer_ = new QTimer(this);
    statusTimer_->setSingleShot(true);
    statusTimer_->setInterval(300);  // 이벤트가 몰려도 변경사항 계산은 한 번만
    connect(statusTimer_, &QTimer::timeout, this, &MainWindow::refreshStatus);
    ignoreTimer_ = new QTimer(this);
    ignoreTimer_->setSingleShot(true);
    ignoreTimer_->setInterval(300);
    connect(ignoreTimer_, &QTimer::timeout, this, &MainWindow::applyTrackignore);
    progressTimer_ = new QTimer(this);
    progressTimer_->setInterval(150);  // 기준 잡는 진행률 표시
    connect(progressTimer_, &QTimer::timeout, this, &MainWindow::showBaselineProgress);

    // 캐릭터를 누르면 그 종류만 보기
    connect(stage_, &CharacterStage::characterClicked, this, [this](int kind) {
        filter_->setCurrentIndex(kind + 1);
        showPage(PageLive);
    });

    // 단축키: Alt+↑ / Backspace 위로, F5 새로고침, Ctrl+F 검색, Ctrl+L 경로 입력
    auto shortcut = [this](const QKeySequence& k, auto fn) {
        auto* s = new QShortcut(k, this);
        connect(s, &QShortcut::activated, this, fn);
    };
    shortcut(QKeySequence(Qt::ALT | Qt::Key_Up), [this] { goUp(); });
    shortcut(QKeySequence(Qt::Key_F5), [this] { refreshAll(); });
    shortcut(QKeySequence::Find, [this] { search_->setFocus(); search_->selectAll(); });
    shortcut(QKeySequence(Qt::CTRL | Qt::Key_L), [this] { pathEdit_->setFocus(); pathEdit_->selectAll(); });
    auto* back = new QShortcut(QKeySequence(Qt::Key_Backspace), browser_);
    back->setContext(Qt::WidgetWithChildrenShortcut);
    connect(back, &QShortcut::activated, this, [this] { goUp(); });

    setPlaceholder(events_, "폴더에 들어가면 감시를 시작해요");
    setPlaceholder(changes_, "감시 중인 폴더가 없어요");
    showNote(diffView_, "파일을 선택하세요");
    controls_->setEnabled(false);
    stage_->say("폴더에 들어가면 지켜볼게!");
    updateWatchButton();
    updateRootLabel();
    LOG_INFO("앱 시작");
}

MainWindow::~MainWindow() {
    cancelBaseline();  // 기준 잡는 스레드를 멈추고 기다린다 (끝난 창을 건드리지 않게)
    delete notifier_;
    LOG_INFO("앱 종료");
}

QWidget* MainWindow::buildHeader() {
    auto* w = new QWidget;
    auto* h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(10);

    upBtn_ = new QPushButton(glyph(Glyph::Up, kInk), "위로");
    upBtn_->setToolTip("상위 폴더로 (Alt+↑, Backspace)");
    connect(upBtn_, &QPushButton::clicked, this, &MainWindow::goUp);
    h->addWidget(upBtn_);
    auto* refresh = new QPushButton(glyph(Glyph::Refresh, kInk), "새로고침");
    refresh->setToolTip("목록과 변경사항 다시 읽기 (F5)");
    connect(refresh, &QPushButton::clicked, this, &MainWindow::refreshAll);
    h->addWidget(refresh);

    // 경로 상자: 지금 보고 있는 폴더. 직접 쳐서 Enter로 이동할 수도 있다 (~ 사용 가능)
    pathEdit_ = new QLineEdit;
    pathEdit_->setObjectName("pathEdit");
    pathEdit_->addAction(glyph(Glyph::Folder, kMuted), QLineEdit::LeadingPosition);
    pathEdit_->setToolTip("폴더 경로를 쳐서 Enter로 이동 (Ctrl+L)");
    pathEdit_->setAccessibleName("지금 폴더 경로");
    connect(pathEdit_, &QLineEdit::returnPressed, this, [this] {
        QString t = pathEdit_->text().trimmed();
        if (t == "~" || t.startsWith("~/")) t = QDir::homePath() + t.mid(1);
        if (QFileInfo(t).isDir()) navigate(t);
        else {
            stage_->say("그런 폴더는 없어");
            pathEdit_->setText(browser_->folder());
        }
    });
    h->addWidget(pathEdit_, 1);

    search_ = new QLineEdit;
    search_->setObjectName("search");
    search_->setPlaceholderText("이름 검색");
    search_->setClearButtonEnabled(true);
    search_->setFixedWidth(220);
    search_->setToolTip("이름에 이 글자가 든 것만 보기 (대소문자 무시, Ctrl+F)");
    search_->setAccessibleName("이름 검색");
    connect(search_, &QLineEdit::textChanged, this, &MainWindow::applySearch);
    h->addWidget(search_);

    watchBtn_ = new QPushButton;
    watchBtn_->setObjectName("watch");
    watchBtn_->setCheckable(true);
    watchBtn_->setMinimumWidth(130);
    connect(watchBtn_, &QPushButton::clicked, this, &MainWindow::toggleWatch);
    // 감시 폴더 밖을 볼 때만 나타나는 버튼: 지금 보는 폴더로 감시를 옮긴다 (감시 중지/시작 버튼은 그대로 상태를 보여 줌)
    switchBtn_ = new QPushButton(glyph(Glyph::Play, Qt::white), "이 폴더 감시하기");
    switchBtn_->setObjectName("switchWatch");
    switchBtn_->setVisible(false);
    connect(switchBtn_, &QPushButton::clicked, this, [this] { watchHere(browser_->folder()); });
    h->addWidget(switchBtn_);
    h->addWidget(watchBtn_);
    return w;
}

// 왼쪽: 자주 가는 폴더 바로가기 + 지금 감시 중인 폴더
QWidget* MainWindow::buildSidebar() {
    auto* side = new QFrame;
    side->setObjectName("sidebar");
    side->setFixedWidth(200);
    auto* v = new QVBoxLayout(side);
    v->setContentsMargins(10, 12, 10, 12);
    v->setSpacing(8);
    auto* title = new QLabel("바로가기");
    title->setObjectName("sideTitle");
    v->addWidget(title);

    quick_ = new QListWidget;
    quick_->setObjectName("quick");
    quick_->setAccessibleName("바로가기");
    quick_->setIconSize(QSize(18, 18));
    struct Place {
        QString label;
        QString path;
    };
    QList<Place> places = {{"홈", QDir::homePath()}};
    const std::pair<QStandardPaths::StandardLocation, const char*> known[] = {
        {QStandardPaths::DesktopLocation, "바탕화면"},
        {QStandardPaths::DownloadLocation, "다운로드"},
        {QStandardPaths::DocumentsLocation, "문서"},
        {QStandardPaths::PicturesLocation, "사진"}};
    for (auto& [loc, label] : known) {
        QString p = QStandardPaths::writableLocation(loc);
        if (!p.isEmpty() && p != QDir::homePath() && QFileInfo(p).isDir()) places.push_back({label, p});
    }
    places.push_back({"실행한 폴더", QDir::currentPath()});
    for (auto& pl : places) {
        auto* it = new QListWidgetItem(glyph(Glyph::Folder, kMuted), pl.label);
        it->setData(PathRole, pl.path);
        it->setToolTip(pl.path);
        quick_->addItem(it);
    }
    connect(quick_, &QListWidget::itemClicked, this,
            [this](QListWidgetItem* it) { navigate(it->data(PathRole).toString()); });
    v->addWidget(quick_, 1);

    auto* other = new QPushButton("다른 폴더…");
    other->setShortcut(QKeySequence::Open);
    other->setToolTip("폴더 고르기 (Ctrl+O)");
    connect(other, &QPushButton::clicked, this, &MainWindow::chooseFolder);
    v->addWidget(other);

    auto* watchTitle = new QLabel("감시 중인 폴더");
    watchTitle->setObjectName("sideTitle");
    v->addWidget(watchTitle);
    rootLabel_ = new QLabel;
    rootLabel_->setObjectName("rootInfo");
    rootLabel_->setWordWrap(true);
    rootLabel_->setTextFormat(Qt::RichText);  // "무거운 폴더 N개는 빼고 봐요"를 눌러서 목록을 보게 링크로
    rootLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::LinksAccessibleByMouse);
    connect(rootLabel_, &QLabel::linkActivated, this, [this](const QString& link) {
        if (link == "excluded") showExcluded();
    });
    v->addWidget(rootLabel_);
    return side;
}

// [탐색기 | 실시간 | 변경사항]              오른쪽: 페이지별 버튼
QWidget* MainWindow::buildBar() {
    auto* w = new QWidget;
    auto* h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(10);

    segBrowser_ = new QPushButton("탐색기");
    segBrowser_->setObjectName("segLeft");
    segLive_ = new QPushButton("실시간");
    segLive_->setObjectName("segMid");
    segChanges_ = new QPushButton("변경사항");
    segChanges_->setObjectName("segRight");
    auto* group = new QButtonGroup(w);
    int page = 0;
    for (auto* b : {segBrowser_, segLive_, segChanges_}) {
        b->setCheckable(true);
        b->setMinimumWidth(130);  // 글자 수가 바뀌어도("변경사항 (12)") 잘리지 않게
        group->addButton(b, page);
        connect(b, &QPushButton::clicked, this, [this, page] { showPage(page); });
        ++page;
    }
    segBrowser_->setChecked(true);
    auto* seg = new QHBoxLayout;
    seg->setSpacing(0);
    seg->addWidget(segBrowser_);
    seg->addWidget(segLive_);
    seg->addWidget(segChanges_);
    h->addLayout(seg);
    h->addStretch(1);

    // 탐색기 페이지: 오른쪽은 비움 (위쪽 버튼으로 충분)
    auto* none = new QWidget;

    // 실시간 페이지: 종류 거르기 + 화면 지우기
    auto* live = new QWidget;
    auto* lh = new QHBoxLayout(live);
    lh->setContentsMargins(0, 0, 0, 0);
    lh->setSpacing(10);
    filter_ = new ArrowCombo;
    filter_->setView(new QListView);  // 펼친 목록에도 스타일이 먹게
    filter_->addItem(dotIcon(QColor("#BFAE9E")), "전체");
    for (int k = 0; k < 4; ++k) filter_->addItem(dotIcon(kKindColor[k]), kKindName[k]);
    filter_->setIconSize(QSize(10, 10));
    filter_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    filter_->setToolTip("이 종류의 이벤트만 보기");
    filter_->setAccessibleName("이벤트 종류 거르기");
    connect(filter_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::applyFilter);
    auto* clear = new QPushButton("화면 지우기");
    clear->setToolTip("목록과 캐릭터 숫자를 0으로");
    connect(clear, &QPushButton::clicked, this, [this] {
        setPlaceholder(events_, "비웠어요");
        stage_->resetCounts();
    });
    lh->addWidget(filter_);
    lh->addWidget(clear);

    // 변경사항 페이지: 기준 시각 + 지금부터 다시
    auto* chg = new QWidget;
    auto* ch = new QHBoxLayout(chg);
    ch->setContentsMargins(0, 0, 0, 0);
    ch->setSpacing(10);
    baseLabel_ = new QLabel;
    baseLabel_->setObjectName("muted");
    auto* resetBtn = new QPushButton("지금부터 다시");
    resetBtn->setToolTip("목록을 비우고, 지금 이후에 바뀌는 것만 보여 줘요");
    connect(resetBtn, &QPushButton::clicked, this, &MainWindow::resetBaseline);
    ch->addWidget(baseLabel_);
    ch->addWidget(resetBtn);

    controls_ = new QStackedWidget;
    controls_->addWidget(none);
    controls_->addWidget(live);
    controls_->addWidget(chg);
    controls_->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    h->addWidget(controls_);
    return w;
}

void MainWindow::showPage(int page) {
    pages_->setCurrentIndex(page);
    controls_->setCurrentIndex(page);
    (page == PageBrowser ? segBrowser_ : page == PageLive ? segLive_ : segChanges_)->setChecked(true);
}

// ---------------- 탐색 ----------------

bool MainWindow::insideRoot(const QString& path) const {
    if (!tracker_.isOpen()) return false;
    QString root = q(tracker_.root());
    return path == root || path.startsWith(root == "/" ? root : root + '/');
}

void MainWindow::navigate(const QString& path) {
    QString canon = QDir(path).canonicalPath();
    if (canon.isEmpty() || !browser_->setFolder(canon)) {
        stage_->say("그 폴더는 열 수 없어");
        LOG_WARN("폴더를 열 수 없음: %s", toStd(path).c_str());
        return;
    }
    pathEdit_->setText(canon);
    upBtn_->setEnabled(canon != "/");
    {  // 바로가기에서 지금 폴더 표시 (바로가기에 없는 폴더면 표시 지움)
        QSignalBlocker b(quick_);
        quick_->setCurrentRow(-1);
        for (int i = 0; i < quick_->count(); ++i)
            if (QDir(quick_->item(i)->data(PathRole).toString()).canonicalPath() == canon) quick_->setCurrentRow(i);
    }
    if (insideRoot(canon)) {  // 감시 폴더 안을 돌아다니는 중: 감시 · 기준은 그대로 (하위 폴더는 이미 감시 중)
        browser_->setMarks(q(tracker_.root()), lastChanges_);
        updateWatchButton();
        return;
    }
    // 아직 아무것도 감시하지 않으면(앱을 막 켰을 때) 처음 들어간 폴더를 감시한다
    if (!tracker_.isOpen()) {
        watchFolder(canon);
        updateWatchButton();
        return;
    }
    // 감시 폴더 밖: 감시는 그대로 두고, 버튼을 "이 폴더 감시하기"로 바꿔 직접 고르게 한다.
    // (위로 한 번 갔다고 지금까지 쌓인 이벤트 · 변경사항이 날아가지 않게)
    browser_->setMarks({}, {});
    updateWatchButton();
    stage_->say("여긴 감시 밖이야. 보려면 '이 폴더 감시하기'");
}

bool MainWindow::watchFolder(const QString& canon) {
    // 이 폴더를 새 감시 폴더로. 단, "/"와 감시 한도(inotify)를 넘는 폴더,
    // 훑는 데 너무 오래 걸리는 곳(/mnt/c 같은 느린 드라이브)은 빼고.
    // 무거운 폴더(.git, node_modules, .cache …)는 원래 빼고 세니 홈 폴더도 보통 들어온다
    QString why;
    long long dirs = 0, limit = Watcher::maxWatches() * 9 / 10;  // 다른 프로그램(VS Code 등) 몫도 남긴다
    if (canon == "/") {
        why = "/ 전체";
    } else {
        Tracker probe;
        probe.prepare(toStd(canon), nullptr);
        dirs = Watcher::countDirs(toStd(canon), [&probe](const std::string& r) { return probe.isIgnored(r); },
                                  limit, 1500);
        if (dirs < 0) why = "훑는 데 너무 오래 걸림";
        else if (dirs > limit) why = QString("폴더 %1개 넘음 (감시 한도 %2개)").arg(limit).arg(Watcher::maxWatches());
    }
    if (!why.isEmpty()) {
        browser_->setMarks({}, {});
        stage_->say(tracker_.isOpen() ? "여긴 너무 커서, 감시는 원래 폴더 그대로 할게"
                                      : "여긴 너무 커서 감시는 안 할게. 더 안쪽으로 들어가 줘");
        LOG_INFO("감시하지 않음: %s (%s)", toStd(canon).c_str(), toStd(why).c_str());
        return false;
    }
    LOG_DEBUG("감시할 폴더 %lld개 (한도 %lld): %s", dirs, limit, toStd(canon).c_str());
    openFolder(canon);
    return true;
}

void MainWindow::watchHere(const QString& here) {
    if (here.isEmpty()) return;
    if (tracker_.isOpen() && here == q(tracker_.root())) {  // 이미 감시 폴더: 쉬는 중이면 다시 시작만
        if (!watching()) startWatch();
        else stage_->say("여긴 벌써 지켜보는 중이야");
    } else if (insideRoot(here)) {
        narrowWatch(here);  // 하위 폴더: 좁히기 (그 안의 변경사항은 남김)
    } else {
        watchFolder(here);  // 상위 · 다른 폴더: 새로 감시
    }
    updateWatchButton();
}

void MainWindow::goUp() {
    QString cur = browser_->folder();
    if (cur.isEmpty() || cur == "/") return;
    QDir d(cur);
    if (d.cdUp()) navigate(d.absolutePath());
}

void MainWindow::refreshAll() {
    browser_->refresh();
    refreshStatus();
}

namespace {
bool onWsl() {
    QFile f("/proc/sys/kernel/osrelease");
    return f.open(QIODevice::ReadOnly) && f.readAll().toLower().contains("microsoft");
}

// WSL: 리눅스 쪽엔 보통 "기본 프로그램"이 없다 → 윈도우 기본 프로그램으로 연다 (pptx → PowerPoint, txt → 메모장)
bool openWithWindows(const QString& path) {
    const QString explorer = QStandardPaths::findExecutable("explorer.exe");
    if (explorer.isEmpty()) return false;
    QProcess conv;  // /home/… → \\wsl.localhost\배포판\home\…
    conv.start("wslpath", {"-w", path});
    if (!conv.waitForFinished(3000) || conv.exitCode() != 0) return false;
    const QString win = QString::fromUtf8(conv.readAllStandardOutput()).trimmed();
    return !win.isEmpty() && QProcess::startDetached(explorer, {win});
}
}  // namespace

void MainWindow::openFile(const QString& path) {
    // WSL이면 윈도우 프로그램으로, 아니면 리눅스 기본 프로그램으로 연다 (xdg-open과 같음)
    if ((onWsl() && openWithWindows(path)) || QDesktopServices::openUrl(QUrl::fromLocalFile(path))) {
        LOG_INFO("파일 열기: %s", toStd(path).c_str());
        return;
    }
    LOG_WARN("열 프로그램을 찾지 못함: %s", toStd(path).c_str());
    stage_->say("이 파일을 열 프로그램이 없어");
}

void MainWindow::chooseFolder() {
    // 앱 스타일을 따르게 Qt 자체 대화상자를 쓰고, 폴더 고르기에 필요 없는 "파일 형식" 줄은 숨긴다
    QFileDialog d(this, "열 폴더 고르기", browser_->folder().isEmpty() ? QDir::homePath() : browser_->folder());
    d.setFileMode(QFileDialog::Directory);
    d.setOptions(QFileDialog::ShowDirsOnly | QFileDialog::DontUseNativeDialog);
    d.setLabelText(QFileDialog::LookIn, "위치");
    d.setLabelText(QFileDialog::FileName, "폴더");
    d.setLabelText(QFileDialog::Accept, "이 폴더 열기");
    d.setLabelText(QFileDialog::Reject, "취소");
    for (const char* name : {"fileTypeCombo", "fileTypeLabel"})
        if (auto* w = d.findChild<QWidget*>(name)) w->hide();
    d.resize(820, 520);
    if (d.exec() == QDialog::Accepted && !d.selectedFiles().isEmpty()) navigate(d.selectedFiles().first());
}

// ---------------- 감시 ----------------

void MainWindow::openFolder(const QString& path) {
    cancelBaseline();
    if (watching()) stopWatch();
    std::string err;
    deletedSinceBase_.clear();
    recreated_.clear();
    lastChanges_.clear();
    // 폴더 · 무시 목록만 바로 정하고, 기준(지금 상태 기억)은 따로 도는 스레드에서 잡는다.
    // 그 사이에도 감시는 바로 시작해서 실시간 이벤트는 처음부터 보인다
    if (!tracker_.prepare(toStd(path), &err)) {
        warn(this, "폴더를 열 수 없어요", q(err));
        return;
    }
    pendingSubs_.clear();
    for (const QString& rel : alsoWatch_.value(q(tracker_.root()))) tracker_.includeAlso(toStd(rel));  // 전에 다시 넣은 것
    feed_.reset(tracker_.root(), [this](const std::string& rel) { return tracker_.before(rel); });
    baseTime_ = QDateTime::currentSecsSinceEpoch();
    LOG_INFO("감시 폴더: %s", tracker_.root().c_str());
    controls_->setEnabled(true);
    setPlaceholder(events_, "아직 이벤트 없음");
    stage_->resetCounts();
    if (!insideRoot(browser_->folder())) {
        browser_->setFolder(q(tracker_.root()));
        pathEdit_->setText(browser_->folder());
    }
    startBaseline(true);
    startWatch();
    if (watching()) stage_->say("여기를 지켜볼게!");
}

void MainWindow::narrowWatch(const QString& here) {
    // 기준을 아직 잡는 중이면 옮길 기준이 없으니 그냥 새로 감시
    if (!tracker_.hasBaseline() || jobKind_ != JobNone) {
        watchFolder(here);
        return;
    }
    const QString oldRoot = q(tracker_.root());
    const QString sub = here.mid(oldRoot == "/" ? 1 : oldRoot.size() + 1);
    const QString pre = sub + "/";
    const bool was = watching();
    if (was) {  // 조용히 멈춘다 (stopWatch의 "쉬는 중" 말풍선 없이)
        delete notifier_;
        notifier_ = nullptr;
        watcher_.stop();
    }
    std::string err;
    if (!tracker_.narrowTo(toStd(sub), &err)) {
        warn(this, "폴더를 열 수 없어요", q(err));
        if (was) startWatch();
        return;
    }
    // 화면 쪽 기억도 새 감시 폴더 기준 경로로 옮긴다 (밖의 것은 버림)
    auto strip = [&pre](const QSet<QString>& s) {
        QSet<QString> out;
        for (const QString& p : s)
            if (p.startsWith(pre)) out.insert(p.mid(pre.size()));
        return out;
    };
    deletedSinceBase_ = strip(deletedSinceBase_);
    recreated_ = strip(recreated_);
    QStringList also;
    for (const QString& a : alsoWatch_.value(oldRoot))
        if (a.startsWith(pre)) also << a.mid(pre.size());
    if (!also.isEmpty()) alsoWatch_[q(tracker_.root())] = also;
    pendingSubs_.clear();
    feed_.reset(tracker_.root(), [this](const std::string& rel) { return tracker_.before(rel); });
    LOG_INFO("감시 좁힘: %s → %s (기준 · 변경사항 유지)", toStd(oldRoot).c_str(), tracker_.root().c_str());
    startWatch();
    stage_->say("여기만 볼게! 지금까지 바뀐 건 그대로 둘게");
}

// ---------------- 기준 잡기 (따로 도는 스레드) ----------------

void MainWindow::startBaseline(bool fresh) {
    cancelBaseline();
    pendingSubs_.clear();  // 전체를 새로 훑으니 다시 넣은 폴더도 같이 들어간다
    auto prog = std::make_shared<Tracker::Progress>();
    progress_ = prog;
    jobKind_ = fresh ? JobFresh : JobReset;
    const quint64 gen = ++jobGen_;
    const qint64 started = QDateTime::currentSecsSinceEpoch();
    // 스레드에는 복사본만 넘긴다 (tracker_는 화면 스레드 것)
    std::string root = tracker_.root();
    std::vector<std::string> ignore = tracker_.ignorePatterns();
    size_t budget = tracker_.keepBudget();
    baseJob_ = std::thread([this, prog, gen, started, fresh, root, ignore, budget] {
        auto b = std::make_shared<Tracker::Baseline>(Tracker::makeBaseline(root, ignore, budget, prog.get()));
        if (b->cancelled) return;
        // 결과는 화면 스레드로 넘겨서 거기서 바꿔 끼운다 (창이 먼저 닫히면 소멸자가 이 스레드를 기다리고, 넘긴 일은 버려진다)
        QMetaObject::invokeMethod(
            this, [this, b, gen, started, fresh] { finishBaseline(std::move(*b), gen, started, fresh); },
            Qt::QueuedConnection);
    });
    LOG_INFO("기준 잡기 시작: %s", root.c_str());
    progressTimer_->start();
    showBaselineProgress();
}

void MainWindow::cancelBaseline() {
    if (progress_) progress_->cancel = true;
    if (baseJob_.joinable()) baseJob_.join();
    progress_.reset();
    jobKind_ = JobNone;
    if (progressTimer_) progressTimer_->stop();
}

void MainWindow::finishBaseline(Tracker::Baseline&& b, quint64 gen, qint64 started, bool fresh) {
    if (gen != jobGen_) return;  // 그 사이 다른 폴더로 갔거나 다시 잡기를 또 눌렀음
    if (baseJob_.joinable()) baseJob_.join();
    progress_.reset();
    jobKind_ = JobNone;
    progressTimer_->stop();
    const size_t files = b.base.size(), heavy = b.heavySkipped.size();
    tracker_.adopt(std::move(b));
    baseTime_ = started;
    if (!fresh) {  // "기준 다시 잡기": 지금까지의 기억은 버린다
        feed_.clearMemory();
        deletedSinceBase_.clear();
        recreated_.clear();
        stage_->celebrate("여기서부터 다시 볼게!");
    }
    LOG_INFO("기준 잡음: %s (항목 %zu개, 내용 %zuKB 기억, 무거운 폴더 %zu개 뺌)", tracker_.root().c_str(), files,
             tracker_.keptBytes() / 1024, heavy);
    updateRootLabel();
    refreshStatus();
}

QString MainWindow::baselineProgressText() const {
    if (!progress_) return {};
    size_t done = progress_->done, total = progress_->total;
    if (done == 0) return QString("기준 잡는 중… 파일 세는 중 (%1개)").arg(total);
    int pct = total ? int(std::min<size_t>(99, done * 100 / total)) : 0;
    return QString("기준 잡는 중… %1%  (%2 / %3)").arg(pct).arg(done).arg(total);
}

void MainWindow::showBaselineProgress() {
    QString t = baselineProgressText();
    if (t.isEmpty()) return;
    baseLabel_->setText(t);
    updateRootLabel();  // 사이드바에도 (어느 탭에서든 보이게)
    if (!tracker_.hasBaseline()) {  // 처음 여는 중이면 변경사항 목록 자리에도 알려 준다
        setPlaceholder(changes_, t + "\n끝나면 그때부터 바뀐 것을 보여 줘요. 실시간 이벤트는 지금도 보여요.");
        segChanges_->setText("변경사항");
    }
}

// ---------------- 빼고 보는 폴더 · 다시 넣기 ----------------

namespace {
QString excludedReason(const QString& base) {
    if (base == ".git") return "git 내부 기록";
    if (base == "node_modules") return "설치한 JS 패키지";
    if (base == ".cache") return "프로그램 캐시";
    if (base == ".npm") return "npm 캐시";
    if (base == ".vscode-server") return "VS Code 서버 (로그 · 확장)";
    if (base == "build" || base.startsWith("cmake-build-")) return "빌드 결과";
    if (base == "__pycache__") return "파이썬 캐시";
    if (base == ".venv") return "파이썬 가상환경";
    if (base == ".gradle") return "Gradle 캐시";
    if (base == ".local") return "프로그램 데이터 (이 앱의 로그도 여기)";
    return "무거운 폴더";
}
}  // namespace

void MainWindow::showExcluded() {
    if (!tracker_.isOpen()) return;
    QDialog d(this);
    d.setWindowTitle("빼고 보는 폴더");
    d.resize(600, 480);
    auto* v = new QVBoxLayout(&d);
    v->setContentsMargins(18, 16, 18, 16);
    v->setSpacing(12);
    auto* intro = new QLabel(
        "제외 기준: 파일이 많고 변경이 잦지만 직접 작업할 일은 드문 폴더 (예: .git, node_modules)\n"
        "\"이 폴더도 감시하기\"는 앱을 켜 둔 동안만 유지돼요 · 늘 감시하려면 감시 폴더의 .trackignore에 \"!이름\"");
    intro->setWordWrap(true);
    v->addWidget(intro);

    auto* list = new QListWidget;
    list->setObjectName("excluded");
    list->setSelectionMode(QAbstractItemView::NoSelection);
    list->setFocusPolicy(Qt::NoFocus);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);  // 줄은 창 너비에 맞춘다
    const QDir rootDir(q(tracker_.root()));
    auto addRow = [&](const QString& rel, bool watched) {
        auto* row = new QWidget;
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(10, 8, 10, 8);
        long long n = Watcher::countEntries(toStd(rootDir.filePath(rel)), 20000);  // 얼마나 무거운지 (2만에서 멈춤)
        QString count = n > 20000 ? QString("항목 2만 개 넘음") : QString("항목 %1개").arg(n);
        auto* text = new QLabel(QString("<b>%1</b><br><span style=\"color:#8A7A6E;\">%2 · %3</span>")
                                    .arg(rel.toHtmlEscaped(), excludedReason(rel.section('/', -1)), count));
        text->setTextFormat(Qt::RichText);
        h->addWidget(text, 1);
        auto* btn = new QPushButton(watched ? "감시 중" : "이 폴더도 감시하기");
        btn->setEnabled(!watched);
        connect(btn, &QPushButton::clicked, this, [this, rel, btn] {
            watchAlso(rel);
            btn->setText("감시 중");
            btn->setEnabled(false);
        });
        h->addWidget(btn);
        auto* it = new QListWidgetItem(list);
        it->setSizeHint(row->sizeHint());
        list->setItemWidget(it, row);
    };
    for (const auto& rel : tracker_.heavySkipped()) addRow(q(rel), false);
    for (const auto& rel : tracker_.alsoWatched()) addRow(q(rel), true);  // 이미 다시 넣은 것
    if (list->count() == 0) setPlaceholder(list, "빼고 보는 폴더가 없어요");
    v->addWidget(list, 1);

    auto* bottom = new QHBoxLayout;
    bottom->addStretch(1);
    auto* close = new QPushButton("닫기");
    connect(close, &QPushButton::clicked, &d, &QDialog::accept);
    bottom->addWidget(close);
    v->addLayout(bottom);
    d.exec();
}

void MainWindow::watchAlso(const QString& rel) {
    if (!tracker_.isOpen()) return;
    const std::string r = toStd(rel);
    tracker_.includeAlso(r);  // 이제 무시하지 않음 (감시기도 같은 판단을 쓴다)
    QStringList& keep = alsoWatch_[q(tracker_.root())];
    if (!keep.contains(rel)) keep << rel;
    if (watching()) watcher_.addDir(r);  // 감시는 바로 시작
    LOG_INFO("다시 감시: %s", r.c_str());
    stage_->say(rel.section('/', -1) + "도 지켜볼게!");
    // 기준: 전체를 잡는 중이면 처음부터 다시(새 무시 목록으로), 아니면 그 폴더만 잡아 끼워 넣는다
    if (!tracker_.hasBaseline()) startBaseline(true);
    else if (jobKind_ == JobReset) startBaseline(false);
    else {
        if (!pendingSubs_.contains(rel)) pendingSubs_ << rel;
        startSubBaseline();
    }
    updateRootLabel();
}

void MainWindow::startSubBaseline() {
    cancelBaseline();  // 하던 폴더가 있으면 멈추고, 쌓인 것(pendingSubs_)을 한꺼번에 다시
    auto prog = std::make_shared<Tracker::Progress>();
    progress_ = prog;
    jobKind_ = JobSub;
    const quint64 gen = ++jobGen_;
    std::string root = tracker_.root();
    std::vector<std::string> ignore = tracker_.ignorePatterns();
    size_t budget = tracker_.keptBytes() >= tracker_.keepBudget() ? 0 : tracker_.keepBudget() - tracker_.keptBytes();
    std::vector<std::string> subs;
    for (const QString& s : pendingSubs_) subs.push_back(toStd(s));
    baseJob_ = std::thread([this, prog, gen, root, ignore, budget, subs] {
        auto res = std::make_shared<std::vector<std::pair<std::string, Tracker::Baseline>>>();
        size_t left = budget;
        for (const auto& s : subs) {
            auto b = Tracker::makeSubBaseline(root, s, ignore, left, prog.get());
            if (b.cancelled) return;
            left -= std::min(left, b.kept);
            res->emplace_back(s, std::move(b));
        }
        QMetaObject::invokeMethod(
            this, [this, res, gen] { finishSubBaseline(std::move(*res), gen); }, Qt::QueuedConnection);
    });
    progressTimer_->start();
    showBaselineProgress();
}

void MainWindow::finishSubBaseline(std::vector<std::pair<std::string, Tracker::Baseline>>&& res, quint64 gen) {
    if (gen != jobGen_) return;
    if (baseJob_.joinable()) baseJob_.join();
    progress_.reset();
    jobKind_ = JobNone;
    progressTimer_->stop();
    for (auto& [sub, b] : res) {
        LOG_INFO("다시 넣은 폴더 기준 잡음: %s (항목 %zu개)", sub.c_str(), b.base.size());
        tracker_.mergeSub(sub, std::move(b));
    }
    pendingSubs_.clear();
    updateRootLabel();
    refreshStatus();
}

void MainWindow::toggleWatch() {
    // 감시 중 → "감시 중지", 쉬는 중 → "감시 시작"(원래 감시 폴더를 이어서).
    // 다른 폴더로 감시를 옮기는 건 어디서든 따로 "이 폴더 감시하기" 버튼
    QString here = browser_->folder();
    if (watching()) {
        stopWatch();
    } else if (!tracker_.isOpen() && !here.isEmpty()) {
        watchFolder(here);
    } else {
        startWatch();  // 쉬는 동안 바뀐 것도 변경사항에 반영
    }
    updateWatchButton();
}

bool MainWindow::attachWatcher() {
    if (!watcher_.start(tracker_.root())) return false;
    notifier_ = new QSocketNotifier(watcher_.fd(), QSocketNotifier::Read, this);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    connect(notifier_, &QSocketNotifier::activated, this, &MainWindow::onInotifyReady);
#else  // Qt 5.15엔 activated 오버로드가 둘이라 이름으로 연결
    connect(notifier_, SIGNAL(activated(int)), this, SLOT(onInotifyReady()));
#endif
    return true;
}

void MainWindow::applyTrackignore() {
    if (!tracker_.isOpen()) return;
    const std::vector<std::string> before = tracker_.ignorePatterns();
    tracker_.loadIgnore();
    if (tracker_.ignorePatterns() == before) return;  // 같은 내용으로 다시 저장함: 할 일 없음
    LOG_INFO(".trackignore 바뀜: 새 목록으로 감시 · 기준 다시 (%s)", tracker_.root().c_str());
    // inotify 감시는 처음 걸 때 무시 목록을 보고 폴더를 고른다: 새로 넣은 폴더(!build)에도 걸리게 처음부터 다시 건다
    if (watching()) {
        delete notifier_;  // fd를 닫기 전에 떼어야 한다
        notifier_ = nullptr;
        watcher_.stop();
        if (!attachWatcher()) {
            stage_->say(q(watcher_.takeError()));
            updateWatchButton();
            return;
        }
    }
    // 기준도 새 목록으로 (안 그러면 새로 넣은 폴더 안 것이 전부 "새로 생김"으로, 뺀 폴더는 "사라짐"으로 보인다)
    startBaseline(false);
    stage_->say(".trackignore 바뀐 거 반영할게");
}

void MainWindow::startWatch() {
    if (!tracker_.isOpen()) return;
    if (!QFileInfo(q(tracker_.root())).isDir()) {  // 감시하던 폴더가 사라진 뒤 "감시 시작"을 누름
        stage_->say("그 폴더는 없어. '이 폴더 감시하기'로 골라 줘");
        updateWatchButton();
        return;
    }
    // 쉬는 동안 .trackignore가 바뀌었을 수 있다: 새 목록으로 감시를 걸고, 달라졌으면 기준도 새로
    const std::vector<std::string> ignoreBefore = tracker_.ignorePatterns();
    tracker_.loadIgnore();
    const bool ignoreChanged = tracker_.ignorePatterns() != ignoreBefore;
    if (!attachWatcher()) {
        warn(this, "감시를 시작할 수 없어요", q(watcher_.takeError()));
        updateWatchButton();
        return;
    }
    if (ignoreChanged && tracker_.hasBaseline()) startBaseline(false);
    std::string warn = watcher_.takeError();
    stage_->setWatching(true);
    stage_->say(warn.empty() ? QString("감시 시작!") : q(warn));
    updateWatchButton();
    updateRootLabel();
    refreshStatus();  // 쉬는 동안 바뀐 것도 반영
}

void MainWindow::stopWatch() {
    delete notifier_;  // fd를 닫기 전에 떼어야 한다
    notifier_ = nullptr;
    watcher_.stop();
    stage_->setWatching(false);
    stage_->say("쉬는 중… zzz");
    updateWatchButton();
    updateRootLabel();
}

void MainWindow::onInotifyReady() {
    auto events = watcher_.readEvents();
    qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    // 1) 지웠다 다시 만든 파일 기억 (변경사항에 "다시 만듦"으로 표시) — 합치기 전의 이벤트로 판단
    for (auto& e : events) {
        QString path = q(e.path);
        if (e.kind == EventKind::Deleted || (e.kind == EventKind::Moved && !e.fromPath.empty()))
            deletedSinceBase_.insert(e.kind == EventKind::Moved ? q(e.fromPath) : path);
        if ((e.kind == EventKind::Created || e.kind == EventKind::Moved) && deletedSinceBase_.contains(path))
            recreated_.insert(path);
        if (e.path == ".trackignore" || e.fromPath == ".trackignore") ignoreTimer_->start();  // 저장이 끝나면 한 번 반영
    }
    // 2) 같은 파일에 몰린 이벤트는 한 줄로 합치고, 줄마다 무엇이 바뀌었는지 설명을 붙인다
    for (const FeedItem& item : feed_.add(events, nowMs)) {
        if (item.ev.kind == EventKind::Overflow) {
            stage_->say("너무 많아서 몇 개 놓쳤어");
            continue;
        }
        if (item.merged) {
            // 합쳐지며 줄 종류가 바뀌면(지웠다 바로 다시 만듦 → 수정) 캐릭터 숫자와 종류 거르기도 맞춘다
            if (auto* row = findEventRow(item.id)) {
                const auto was = EventKind(row->data(KindRole).toInt());
                updateEventRow(row, item);
                if (was != item.ev.kind) {
                    stage_->recount(was, item.ev.kind);
                    applyFilter();
                }
            }
            continue;
        }
        addEventRow(item, nowMs / 1000);
        stage_->react(item.ev.kind, bubbleFor(item.ev));
    }
    // 3) 감시 폴더 자체가 지워지거나 이름이 바뀌었으면 (안의 파일 이벤트는 위에서 이미 올렸다)
    const auto rc = watcher_.takeRootChange();
    if (rc.kind == Watcher::RootChange::Gone) return rootGone();
    if (rc.kind == Watcher::RootChange::Renamed) rootRenamed(q(rc.newRoot));
    std::string warn = watcher_.takeError();
    if (!warn.empty()) stage_->say(q(warn));
    if (!events.empty()) statusTimer_->start();
    if (watcher_.hasPending()) QTimer::singleShot(2100, this, [this] { if (watching()) onInotifyReady(); });
}

void MainWindow::rootRenamed(const QString& newRoot) {
    const QString oldRoot = q(tracker_.root());
    if (!tracker_.relocate(toStd(newRoot))) return rootGone();
    const QString root = q(tracker_.root());
    feed_.setRoot(tracker_.root());
    if (alsoWatch_.contains(oldRoot)) alsoWatch_[root] = alsoWatch_.take(oldRoot);
    LOG_INFO("감시 폴더 이름 바뀜: %s → %s (감시 · 기준 유지)", toStd(oldRoot).c_str(), toStd(root).c_str());
    // 기준을 잡던 중이면 옛 경로로 잡던 것이라 버려진다: 새 경로로 다시
    const JobKind job = jobKind_;
    if (job == JobFresh || job == JobReset) startBaseline(job == JobFresh);
    else if (job == JobSub) startSubBaseline();
    // 보던 곳이 감시 폴더 안이었으면 새 이름 쪽으로
    const QString here = browser_->folder();
    if (here == oldRoot || here.startsWith(oldRoot + '/')) navigate(root + here.mid(oldRoot.size()));
    stage_->say(QString("%1(으)로 이름이 바뀌었네. 계속 볼게!").arg(QFileInfo(root).fileName()));
    updateWatchButton();
}

void MainWindow::rootGone() {
    const QString oldRoot = q(tracker_.root());
    LOG_WARN("감시 폴더가 사라짐: %s", toStd(oldRoot).c_str());
    cancelBaseline();
    stopWatch();
    // 보던 곳이 사라진 폴더 안이었으면, 남아 있는 가장 가까운 상위 폴더로
    QString here = browser_->folder();
    if (here == oldRoot || here.startsWith(oldRoot + '/')) {
        while (!QFileInfo(here).isDir() && here != "/") here = QFileInfo(here).path();
        navigate(here);
    }
    refreshStatus();  // 기준에 있던 것이 전부 "사라짐"으로 보인다 (무엇이 있었는지 남겨 둠)
    stage_->say(QString("%1 폴더가 사라졌어!").arg(QFileInfo(oldRoot).fileName()));
    updateWatchButton();
}

void MainWindow::updateEventRow(QListWidgetItem* it, const FeedItem& item) {
    const FsEvent& e = item.ev;
    QString text = e.kind == EventKind::Moved ? q(e.fromPath) + "  →  " + q(e.path) : q(e.path);
    it->setText((e.isDir ? "[폴더] " : "") + text);
    it->setData(KindRole, int(e.kind));
    it->setData(PillRole, isRename(e) ? QString("이름 변경") : QString(kKindName[int(e.kind)]));
    it->setData(DetailRole, q(item.detail));
    it->setData(SearchRole, text);
    it->setToolTip(item.detail.empty() ? text : text + "\n" + q(item.detail));
    // 내용이 바뀌면 줄 높이도 바뀔 수 있다
    it->setSizeHint(QSize());
}

QListWidgetItem* MainWindow::findEventRow(quint64 id) const {
    // 합쳐지는 줄은 방금(350ms 안) 올린 줄이라 맨 위 근처에 있다
    for (int i = 0; i < std::min(events_->count(), 200); ++i)
        if (events_->item(i)->data(IdRole).toULongLong() == id) return events_->item(i);
    return nullptr;
}

void MainWindow::addEventRow(const FeedItem& item, qint64 when) {
    if (events_->count() == 1 && isPlaceholder(events_->item(0))) events_->clear();
    auto* it = new QListWidgetItem;
    it->setData(IdRole, quint64(item.id));
    it->setData(TimeRole, QDateTime::fromSecsSinceEpoch(when).toString("HH:mm:ss"));
    updateEventRow(it, item);
    events_->insertItem(0, it);
    applyFilter();
    while (events_->count() > 1000) delete events_->takeItem(events_->count() - 1);
}

void MainWindow::applyFilter() {
    int f = filter_->currentIndex();
    QString s = search_->text().trimmed();
    for (int i = 0; i < events_->count(); ++i) {
        auto* it = events_->item(i);
        if (isPlaceholder(it)) continue;
        bool kindOk = f == 0 || f - 1 == it->data(KindRole).toInt();
        bool textOk = s.isEmpty() || it->data(SearchRole).toString().contains(s, Qt::CaseInsensitive);
        it->setHidden(!(kindOk && textOk));
    }
}

void MainWindow::applySearch() {
    QString s = search_->text().trimmed();
    browser_->setFilter(s);
    applyFilter();
    for (int i = 0; i < changes_->count(); ++i) {
        auto* it = changes_->item(i);
        if (!isPlaceholder(it)) it->setHidden(!s.isEmpty() && !it->text().contains(s, Qt::CaseInsensitive));
    }
}

// ---------------- 변경사항 ----------------

void MainWindow::refreshStatus() {
    if (!tracker_.isOpen()) return;
    if (!tracker_.hasBaseline()) {  // 아직 기준을 잡는 중: 비교할 게 없다
        showBaselineProgress();
        if (insideRoot(browser_->folder())) browser_->refresh();
        return;
    }
    QString keep = changes_->currentItem() ? changes_->currentItem()->data(PathRole).toString() : QString();
    auto list = tracker_.status();
    lastChanges_.clear();
    {
        QSignalBlocker block(changes_);
        changes_->clear();
        for (auto& c : list) {
            lastChanges_.insert(q(c.path), c.status);
            auto* it = new QListWidgetItem(q(c.path));
            it->setData(PathRole, q(c.path));
            it->setData(StatusRole, int(c.status));
            it->setData(KindRole, statusKind(c.status));
            bool again = c.status == 'M' && recreated_.contains(q(c.path));
            it->setData(PillRole, again ? QString("다시 만듦") : statusText(c.status));
            it->setToolTip(again ? q(c.path) + " — 기준 이후 지웠다가 같은 이름으로 다시 만들었어요" : q(c.path));
            changes_->addItem(it);
            if (q(c.path) == keep) changes_->setCurrentRow(changes_->count() - 1);
        }
        if (list.empty()) setPlaceholder(changes_, "바뀐 파일 없음");
        else if (!changes_->currentItem()) changes_->setCurrentRow(0);
    }
    segChanges_->setText(list.empty() ? "변경사항" : QString("변경사항 (%1)").arg(list.size()));
    baseLabel_->setText(progress_ ? baselineProgressText()  // "다시 잡기" 중이면 진행률을 계속 보여 준다
                                  : QDateTime::fromSecsSinceEpoch(baseTime_).toString("HH:mm:ss") + " 이후");
    // 탐색기: 감시 폴더 안을 보고 있으면 목록을 다시 읽고 바뀐 파일에 표시
    if (insideRoot(browser_->folder())) {
        browser_->refresh();
        browser_->setMarks(q(tracker_.root()), lastChanges_);
    }
    applySearch();
    showChangeDiff();
}

void MainWindow::resetBaseline() {
    if (!tracker_.isOpen()) return;
    // 새 기준이 다 잡힐 때까지는 지금 기준으로 계속 보여 주고, 다 되면 바꿔 끼운다 (finishBaseline)
    tracker_.loadIgnore();
    startBaseline(false);
}

void MainWindow::showChangeDiff() {
    auto* it = changes_->currentItem();
    if (isPlaceholder(it)) return showNote(diffView_, "파일을 선택하세요");
    std::string rel = toStd(it->data(PathRole).toString());
    renderDiff(rel, char(it->data(StatusRole).toInt()), tracker_.before(rel), tracker_.working(rel));
}

void MainWindow::renderDiff(const std::string& rel, char status, const std::optional<std::string>& before,
                            const std::optional<std::string>& after) {
    QTextEdit* view = diffView_;
    const bool isDoc = office::isOffice(rel);
    const QString maxMb = QString::number(Tracker::kMaxKeep / (1024 * 1024));
    if (!rel.empty() && rel.back() == '/') return showNote(view, status == 'A' ? "새 폴더" : "삭제된 폴더");
    if (status != 'A' && !before) {  // 기준 때 내용을 안 담아 둔 파일
        switch (tracker_.whyNoBefore(rel)) {
            case NoBefore::Binary:
                return showNote(view, isDoc ? "기준 때 문서 글자를 읽지 못했어요 (저장 도중이었거나 손상된 파일)."
                                            : "바이너리 파일이라 줄 비교를 하지 않아요.");
            case NoBefore::OverBudget:
                return showNote(view, QString("폴더가 커서 이 파일의 기준 내용은 담아 두지 못했어요. "
                                              "(기준 내용은 모두 합쳐 %1MB까지만 기억해요)")
                                          .arg(Tracker::kKeepBudget / (1024 * 1024)));
            case NoBefore::TooBig:
                return showNote(view, isDoc ? QString("100MB가 넘는 문서는 비교하지 않아요.")
                                            : QString("%1MB가 넘는 파일은 줄 비교를 하지 않아요.").arg(maxMb));
            default: return showNote(view, "줄 비교를 할 수 없는 파일이에요.");
        }
    }
    if (status != 'D' && !after) {  // 지금 파일이 너무 크거나, 그 사이 지워졌거나, 문서를 못 읽음
        QFileInfo fi(QDir(q(tracker_.root())).filePath(q(rel)));
        if (isDoc && fi.exists()) return showNote(view, "문서 글자를 읽지 못했어요 (저장 도중이거나 손상된 파일).");
        return showNote(view, fi.exists() && fi.size() > qint64(Tracker::kMaxKeep)
                                  ? QString("%1MB가 넘는 파일은 줄 비교를 하지 않아요.").arg(maxMb)
                                  : QString("파일을 읽을 수 없어요."));
    }
    std::string a = before.value_or(""), b = after.value_or("");
    if (Tracker::isBinary(a) || Tracker::isBinary(b))
        return showNote(view, QString("바이너리 파일 (%1 → %2 바이트)").arg(a.size()).arg(b.size()));
    auto lines = Tracker::diffLines(a, b);
    if (lines.empty()) return showNote(view, "빈 파일");

    int added = 0, removed = 0;
    for (auto& l : lines) added += l.op == '+', removed += l.op == '-';
    view->clear();
    QTextCursor cur(view->document());
    QTextBlockFormat bf;
    QTextCharFormat cf;
    cf.setForeground(kMuted);
    cf.setFontWeight(QFont::Bold);
    cur.setCharFormat(cf);
    cur.insertText(q(rel) + QString("    +%1  −%2").arg(added).arg(removed) +
                   (added + removed == 0 ? (isDoc ? "   (글자 · 도형 · 표는 그대로예요. 서식만 바뀐 것 같아요)" : "   (내용 같음)")
                                         : "") +
                   (isDoc ? "   · 문서 안의 글자 · 도형 · 그림 · 표를 비교 (▸ 줄이 개체)" : ""));
    cf.setFontWeight(QFont::Normal);

    // 보여 줄 줄 고르기: 바뀐 줄 앞뒤 3줄만 두고, 그 사이 안 바뀐 줄은 "⋯ N줄 같음" 한 줄로 접는다
    constexpr size_t kContext = 3;
    std::vector<char> show(lines.size(), 0);
    for (size_t i = 0; i < lines.size(); ++i)
        if (lines[i].op != ' ')
            for (size_t j = i >= kContext ? i - kContext : 0; j <= std::min(lines.size() - 1, i + kContext); ++j)
                show[j] = 1;
    if (added + removed == 0) std::fill(show.begin(), show.end(), 1);  // 같으면 전부 (접을 이유가 없음)

    // 이어진 "지운 줄들" 다음 "넣은 줄들"은 하나씩 짝지어, 줄 안에서 바뀐 글자를 진하게 칠한다
    std::vector<std::vector<DiffLine>> segs(lines.size());
    for (size_t i = 0; i < lines.size();) {
        if (lines[i].op != '-') {
            ++i;
            continue;
        }
        size_t d0 = i;
        while (i < lines.size() && lines[i].op == '-') ++i;
        size_t a0 = i;
        while (i < lines.size() && lines[i].op == '+') ++i;
        size_t pairs = std::min(a0 - d0, i - a0);
        for (size_t k = 0; k < pairs; ++k) {
            const std::string &x = lines[d0 + k].text, &y = lines[a0 + k].text;
            if (x.size() > 2000 || y.size() > 2000) continue;
            auto cd = Tracker::diffChars(x, y);
            for (auto& s : cd) {
                if (s.op != '+') segs[d0 + k].push_back(s);
                if (s.op != '-') segs[a0 + k].push_back(s);
            }
        }
    }

    constexpr size_t kMaxShownLines = 3000;  // 한 줄씩 넣는 게 느려서 너무 많으면 앞부분만
    size_t shown = 0;
    auto note = [&](const QString& t) {
        bf.setBackground(QColor("#FAF6F1"));
        cf.setForeground(kMuted);
        cf.setBackground(Qt::transparent);
        cur.insertBlock(bf, cf);
        cur.insertText(t);
    };
    for (size_t i = 0; i < lines.size(); ++i) {
        if (!show[i]) {
            size_t j = i;
            while (j < lines.size() && !show[j]) ++j;
            note(QString("   ⋯ %1줄 같음").arg(j - i));
            i = j - 1;
            continue;
        }
        if (++shown > kMaxShownLines) {
            note(QString("   … 나머지는 생략했어요 (줄이 너무 많아요)"));
            break;
        }
        const DiffLine& l = lines[i];
        bool add = l.op == '+', del = l.op == '-';
        QColor lineBg = add ? QColor("#E7F6EC") : del ? QColor("#FDECEC") : QColor(Qt::white);
        QColor ink = add ? QColor("#1E7A3C") : del ? QColor("#B03A37") : kInk;
        bf.setBackground(lineBg);
        cf.setForeground(ink);
        cf.setBackground(Qt::transparent);
        cur.insertBlock(bf, cf);
        cur.insertText(QString(QChar::fromLatin1(l.op)) + "  ");
        if (segs[i].empty()) {
            cur.insertText(q(l.text));
            continue;
        }
        for (auto& s : segs[i]) {  // 줄 안에서 바뀐 글자만 진한 배경
            QTextCharFormat sf = cf;
            if (s.op != ' ') {
                sf.setBackground(add ? QColor("#B5E6C4") : QColor("#F7C4C2"));
                sf.setFontWeight(QFont::Bold);
            }
            cur.insertText(q(s.text), sf);
        }
    }
    view->moveCursor(QTextCursor::Start);
}

void MainWindow::updateWatchButton() {
    const QString here = browser_->folder();
    const bool outside = tracker_.isOpen() && !here.isEmpty() && !insideRoot(here);
    // 감시 폴더 그 자체가 아니면(위든 아래든) "이 폴더 감시하기"를 띄운다
    const bool elsewhere = tracker_.isOpen() && !here.isEmpty() && here != q(tracker_.root());
    const bool on = watching();
    // 감시 중지/시작 버튼은 늘 "감시 폴더"의 상태 (밖을 보고 있어도 빨강 = 감시 중)
    watchBtn_->setEnabled(tracker_.isOpen() || !here.isEmpty());
    watchBtn_->setChecked(on);
    // 감시 폴더가 아닌 곳을 볼 때 "이 폴더 감시하기"를 옆에 띄운다
    //  · 상위 · 다른 폴더(감시 밖): 감시를 그 폴더로 옮긴다 (넓히기)
    //  · 하위 폴더(감시 안): 감시를 그 폴더로 좁힌다
    switchBtn_->setVisible(elsewhere);
    if (elsewhere) {
        QString root = q(tracker_.root()), home = QDir::homePath();
        QString shown = root.startsWith(home) ? "~" + root.mid(home.size()) : root;
        switchBtn_->setToolTip(QString("지금 감시: %1 (%2)\n누르면 %3 기준도 새로 잡아요")
                                   .arg(shown, on ? "감시 중" : "쉬는 중",
                                        outside ? "감시를 지금 보는 폴더로 옮기고"
                                                : "감시를 이 하위 폴더로 좁히고"));
    }
    watchBtn_->setText(on ? "감시 중지" : "감시 시작");
    watchBtn_->setIcon(glyph(on ? Glyph::Stop : Glyph::Play, Qt::white));
    watchBtn_->setToolTip(on ? QString("폴더 %1개 감시 중 — 누르면 잠시 쉬어요").arg(watcher_.watchCount())
                             : QString("감시 폴더를 이어서 감시 (쉬는 동안 바뀐 것도 반영)"));
    updateRootLabel();  // 사이드바 상태 표시도 같이
}

void MainWindow::updateRootLabel() {
    if (!tracker_.isOpen()) {
        rootLabel_->setText("없음 — 폴더에 들어가면 그 폴더를 감시해요");
        return;
    }
    QString root = q(tracker_.root());
    QString home = QDir::homePath();
    QString shown = root.startsWith(home) ? "~" + root.mid(home.size()) : root;
    // 무거운 폴더(.git, node_modules, .cache …)를 뺐으면 몇 개인지 링크로 보여 준다 → 누르면 목록 창
    const auto& heavy = tracker_.heavySkipped();
    // 맨 위에 상태를 크게: 초록 ● 감시 중 / 회색 ● 쉬는 중. 지금 보는 곳이 감시 밖이면 그것도 알려 준다
    QString html = watching()                  ? QString("<span style=\"color:#2E8A4E; font-weight:600;\">● 감시 중</span><br>")
                   : !QFileInfo(root).isDir() ? QString("<span style=\"color:#C0392B; font-weight:600;\">● 폴더가 사라졌어요</span><br>")
                                              : QString("<span style=\"color:#8A7A6E; font-weight:600;\">● 쉬는 중</span><br>");
    html += shown.toHtmlEscaped();
    const QString here = browser_->folder();
    if (!here.isEmpty() && !insideRoot(here))
        html += "<br><span style=\"color:#7A5CC7;\">지금 보는 곳은 감시 밖</span>";
    else if (!here.isEmpty() && here != root)
        html += "<br><span style=\"color:#8A7A6E;\">지금 보는 곳은 감시 안쪽</span>";
    if (!heavy.empty())
        html += QString("<br><a href=\"excluded\" style=\"color:#7A5CC7;\">무거운 폴더 %1개는 빼고 봐요 ›</a>")
                    .arg(heavy.size());
    if (!tracker_.alsoWatched().empty())
        html += QString("<br><span style=\"color:#8A7A6E;\">다시 넣은 폴더 %1개</span>").arg(tracker_.alsoWatched().size());
    if (progress_) {
        size_t done = progress_->done, total = progress_->total;
        html += done && total ? QString("<br>기준 잡는 중 %1%").arg(std::min<size_t>(99, done * 100 / total))
                              : QString("<br>기준 잡는 중…");
    }
    rootLabel_->setText(html);
    rootLabel_->setToolTip(root + "\n안쪽 폴더로 다니면 감시는 그대로, 바깥으로 나가면 그 폴더를 새로 감시해요" +
                           (heavy.empty() ? QString() : QString("\n\n\"무거운 폴더\"를 누르면 뺀 폴더를 보고 다시 넣을 수 있어요")));
    setWindowTitle("부엉이 파일 지킴이 — " + shown);
}
