#include "MainWindow.h"

#include <QApplication>
#include <QButtonGroup>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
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
    connect(watchBtn_, &QPushButton::clicked, this, &MainWindow::toggleWatch);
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
    rootLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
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
    for (int i = 0; i < quick_->count(); ++i)  // 바로가기에서 지금 폴더 표시
        if (QDir(quick_->item(i)->data(PathRole).toString()).canonicalPath() == canon) {
            QSignalBlocker b(quick_);
            quick_->setCurrentRow(i);
        }
    if (insideRoot(canon)) {  // 감시 폴더 안을 돌아다니는 중: 감시 · 기준은 그대로
        browser_->setMarks(q(tracker_.root()), lastChanges_);
        return;
    }
    // 감시 폴더 밖: 그 폴더를 새로 감시한다. 단, "/"나 아주 큰 폴더는 통째로 감시하지 않는다
    constexpr long long kMaxEntries = 30000;
    if (canon == "/" || Watcher::countEntries(toStd(canon), kMaxEntries) > kMaxEntries) {
        browser_->setMarks({}, {});
        stage_->say(tracker_.isOpen() ? "여긴 너무 커서, 감시는 원래 폴더 그대로 할게"
                                      : "여긴 너무 커서 감시는 안 할게. 더 안쪽으로 들어가 줘");
        LOG_INFO("너무 큰 폴더라 감시하지 않음: %s", toStd(canon).c_str());
        return;
    }
    openFolder(canon);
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

void MainWindow::openFile(const QString& path) {
    // 리눅스 기본 프로그램으로 연다 (xdg-open과 같음)
    if (QDesktopServices::openUrl(QUrl::fromLocalFile(path))) {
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
    if (watching()) stopWatch();
    std::string err;
    deletedSinceBase_.clear();
    recreated_.clear();
    if (!tracker_.open(toStd(path), &err)) {
        warn(this, "폴더를 열 수 없어요", q(err));
        return;
    }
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
    refreshStatus();
    startWatch();
    if (watching()) stage_->say("여기를 지켜볼게!");
}

void MainWindow::toggleWatch() {
    if (watching()) stopWatch();
    else startWatch();
}

void MainWindow::startWatch() {
    if (!tracker_.isOpen()) return;
    if (!watcher_.start(tracker_.root())) {
        warn(this, "감시를 시작할 수 없어요", q(watcher_.takeError()));
        updateWatchButton();
        return;
    }
    notifier_ = new QSocketNotifier(watcher_.fd(), QSocketNotifier::Read, this);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    connect(notifier_, &QSocketNotifier::activated, this, &MainWindow::onInotifyReady);
#else  // Qt 5.15엔 activated 오버로드가 둘이라 이름으로 연결
    connect(notifier_, SIGNAL(activated(int)), this, SLOT(onInotifyReady()));
#endif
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
        if (e.path == ".trackignore") tracker_.loadIgnore();
    }
    // 2) 같은 파일에 몰린 이벤트는 한 줄로 합치고, 줄마다 무엇이 바뀌었는지 설명을 붙인다
    for (const FeedItem& item : feed_.add(events, nowMs)) {
        if (item.ev.kind == EventKind::Overflow) {
            stage_->say("너무 많아서 몇 개 놓쳤어");
            continue;
        }
        if (item.merged) {
            if (auto* row = findEventRow(item.id)) updateEventRow(row, item);
            continue;
        }
        addEventRow(item, nowMs / 1000);
        stage_->react(item.ev.kind, bubbleFor(item.ev));
    }
    std::string warn = watcher_.takeError();
    if (!warn.empty()) stage_->say(q(warn));
    if (!events.empty()) statusTimer_->start();
    if (watcher_.hasPending()) QTimer::singleShot(2100, this, [this] { if (watching()) onInotifyReady(); });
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
    baseLabel_->setText(QDateTime::fromSecsSinceEpoch(baseTime_).toString("HH:mm:ss") + " 이후");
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
    tracker_.resetBaseline();
    feed_.clearMemory();
    deletedSinceBase_.clear();
    recreated_.clear();
    baseTime_ = QDateTime::currentSecsSinceEpoch();
    LOG_INFO("기준 다시 잡음: %s", tracker_.root().c_str());
    stage_->celebrate("여기서부터 다시 볼게!");
    refreshStatus();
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
                   (added + removed == 0 ? "   (내용 같음)" : "") + (isDoc ? "   · 문서 안의 글자를 비교" : ""));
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
    bool on = watching();
    watchBtn_->setEnabled(tracker_.isOpen());
    watchBtn_->setChecked(on);
    watchBtn_->setText(on ? "감시 중지" : "감시 시작");
    watchBtn_->setIcon(glyph(on ? Glyph::Stop : Glyph::Play, Qt::white));
    watchBtn_->setToolTip(on ? QString("폴더 %1개 감시 중 — 누르면 잠시 쉬어요").arg(watcher_.watchCount())
                             : QString("감시 다시 시작"));
}

void MainWindow::updateRootLabel() {
    if (!tracker_.isOpen()) {
        rootLabel_->setText("없음 — 폴더에 들어가면 그 폴더를 감시해요");
        return;
    }
    QString root = q(tracker_.root());
    QString home = QDir::homePath();
    QString shown = root.startsWith(home) ? "~" + root.mid(home.size()) : root;
    rootLabel_->setText(shown + (watching() ? "" : "\n(쉬는 중)"));
    rootLabel_->setToolTip(root + "\n안쪽 폴더로 다니면 감시는 그대로, 바깥으로 나가면 그 폴더를 새로 감시해요");
    setWindowTitle("부엉이 파일 지킴이 — " + shown);
}
