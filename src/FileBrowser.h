#pragma once
// 파일 탐색기 목록: 지금 폴더의 폴더 · 파일을 보여 준다 (폴더 먼저, 이름순, 읽기 쉬운 크기, 수정 시각).
// 두 번 누르거나 Enter → 폴더면 들어가고, 파일이면 기본 프로그램으로 연다 (신호만 보내고 처리는 MainWindow).
// 감시 중인 폴더 안이면 기준 이후 바뀐 파일에 표시를 붙인다.
#include <QHash>
#include <QString>
#include <QWidget>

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

protected:
    bool eventFilter(QObject* obj, QEvent* e) override;

private:
    void fill();
    void applyFilter();
    void applyMarks();
    QString relOf(const QString& absPath) const;  // 감시 폴더 기준 상대 경로 (밖이면 빈 문자열)

    QTreeWidget* tree_ = nullptr;
    QString folder_, filter_, root_;
    QHash<QString, char> changes_;
};
