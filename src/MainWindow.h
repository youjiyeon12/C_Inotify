#pragma once
#include <QHash>
#include <QMainWindow>
#include <QSet>
#include <optional>
#include <string>

#include "LiveFeed.h"
#include "Tracker.h"
#include "Watcher.h"

class CharacterStage;
class FileBrowser;
class HardwarePanel;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QSocketNotifier;
class QStackedWidget;
class QTextEdit;
class QTimer;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;
    // 탐색기로 그 폴더에 간다. 감시 폴더 안이면 감시는 그대로, 밖이면 그 폴더를 새로 감시한다 (섞는 방식)
    void navigate(const QString& path);

private slots:
    void onInotifyReady();

private:
    enum Page { PageBrowser = 0, PageLive = 1, PageChanges = 2 };
    QWidget* buildHeader();
    QWidget* buildSidebar();
    QWidget* buildBar();
    void showPage(int page);

    void chooseFolder();
    void goUp();
    void refreshAll();
    void openFile(const QString& path);
    void openFolder(const QString& path);  // 이 폴더를 새 감시 폴더로 (기준도 새로)
    bool insideRoot(const QString& path) const;
    void toggleWatch();
    void startWatch();
    void stopWatch();
    bool watching() const { return watcher_.fd() >= 0; }
    void addEventRow(const FeedItem& item, qint64 when);
    void updateEventRow(QListWidgetItem* it, const FeedItem& item);
    QListWidgetItem* findEventRow(quint64 id) const;
    void applyFilter();  // 실시간 목록: 종류 거르기 + 검색어
    void applySearch();  // 검색어를 세 페이지 모두에 적용

    void refreshStatus();
    void showChangeDiff();
    void resetBaseline();
    void renderDiff(const std::string& rel, char status, const std::optional<std::string>& before,
                    const std::optional<std::string>& after);
    void updateWatchButton();
    void updateRootLabel();

    Tracker tracker_;
    Watcher watcher_;
    LiveFeed feed_;
    QSocketNotifier* notifier_ = nullptr;
    QTimer* statusTimer_ = nullptr;
    qint64 baseTime_ = 0;
    QSet<QString> deletedSinceBase_, recreated_;  // 지웠다 다시 만든 파일 표시용
    QHash<QString, char> lastChanges_;            // 기준 이후 바뀐 것 (탐색기 표시용)

    CharacterStage* stage_ = nullptr;
    HardwarePanel* hardware_ = nullptr;
    FileBrowser* browser_ = nullptr;
    QLineEdit* pathEdit_ = nullptr;
    QLineEdit* search_ = nullptr;
    QLabel* rootLabel_ = nullptr;
    QLabel* baseLabel_ = nullptr;
    QListWidget* quick_ = nullptr;
    QPushButton* upBtn_ = nullptr;
    QPushButton* watchBtn_ = nullptr;
    QPushButton* segBrowser_ = nullptr;
    QPushButton* segLive_ = nullptr;
    QPushButton* segChanges_ = nullptr;
    QStackedWidget* pages_ = nullptr;     // 탐색기 / 실시간 목록 / 변경사항
    QStackedWidget* controls_ = nullptr;  // 오른쪽 위 버튼들 (페이지마다 다름)
    QComboBox* filter_ = nullptr;
    QListWidget* events_ = nullptr;
    QListWidget* changes_ = nullptr;
    QTextEdit* diffView_ = nullptr;
};
