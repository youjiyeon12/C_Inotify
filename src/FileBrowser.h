#pragma once
// 파일 탐색기 목록: 지금 폴더의 폴더 · 파일을 보여 준다 (폴더 먼저, 이름순, 읽기 쉬운 크기, 수정 시각).
// 두 번 누르거나 Enter → 폴더면 들어가고, 파일이면 기본 프로그램으로 연다 (신호만 보내고 처리는 MainWindow).
// 감시 중인 폴더 안이면 기준 이후 바뀐 파일에 표시를 붙인다.
// 윈도우 탐색기처럼 우클릭 메뉴와 단축키로 파일을 다룬다:
//   잘라내기 Ctrl+X · 복사 Ctrl+C · 붙여넣기 Ctrl+V · 이름 바꾸기 F2 · 휴지통으로 Delete · 새 폴더 Ctrl+Shift+N
#include <QHash>
#include <QString>
#include <QStringList>
#include <QWidget>

class QAction;
class QTreeWidget;
class QTreeWidgetItem;

class FileBrowser : public QWidget {
    Q_OBJECT
public:
    explicit FileBrowser(QWidget* parent = nullptr);
    bool setFolder(const QString& absPath);  // 못 열면 false (목록은 그대로)
    QString folder() const { return folder_; }
    void refresh();                          // 같은 폴더 다시 읽기 (선택 · 스크롤 유지)
    void setFilter(const QString& text);     // 이름에 이 글자가 든 것만 (대소문자 무시)
    // 감시 폴더(root)와 기준 이후 바뀐 것(상대 경로 → 'A' 생김 / 'M' 고쳐짐 / 'D' 사라짐)
    void setMarks(const QString& root, const QHash<QString, char>& changes);
    int visibleCount() const;

signals:
    void folderActivated(const QString& absPath);
    void fileActivated(const QString& absPath);
    void watchRequested(const QString& absPath);    // 메뉴 "이 폴더 감시하기"
    void changesRequested(const QString& absPath);  // 메뉴 "바뀐 내용 보기"
    void message(const QString& text);              // 부엉이 말풍선으로 알릴 것

protected:
    bool eventFilter(QObject* obj, QEvent* e) override;

private:
    void fill();
    void applyFilter();
    void applyMarks();
    QString relOf(const QString& absPath) const;  // 감시 폴더 기준 상대 경로 (밖이면 빈 문자열)

    // 우클릭 메뉴 · 파일 다루기
    void showMenu(const QPoint& pos);
    QStringList selectedPaths() const;  // ".."과 안내 줄은 뺀다
    QTreeWidgetItem* itemFor(const QString& absPath) const;
    void selectPaths(const QStringList& paths);
    void copySelection(bool cut);
    void paste();
    void trashSelection();
    void createNew(bool dir);
    void startRename();
    void finishRename(QTreeWidgetItem* it, int col);
    void copyPathText(const QStringList& paths);

    QTreeWidget* tree_ = nullptr;
    QString folder_, filter_, root_;
    QHash<QString, char> changes_;
    QTreeWidgetItem* renaming_ = nullptr;  // 이름을 고치는 중인 줄
    bool refreshLater_ = false;            // 이름 고치는 동안 들어온 새로고침은 끝난 뒤에
    QAction *actOpen_, *actCut_, *actCopy_, *actPaste_, *actRename_, *actTrash_, *actCopyPath_, *actNewFolder_,
        *actNewFile_;
};
