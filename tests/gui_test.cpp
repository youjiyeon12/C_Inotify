// 화면 테스트: 실제 창(MainWindow, FileBrowser)을 화면 없이(offscreen) 띄워서 버튼을 누르고 결과를 본다.
// 실행: QT_QPA_PLATFORM=offscreen ./build/gui_test   (make test가 알아서 붙여 준다)
#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTimer>
#include <QTreeWidget>
#include <QtTest>

#include "FileBrowser.h"
#include "MainWindow.h"

namespace {
void put(const QString& path, const QByteArray& data) {
    QDir().mkpath(QFileInfo(path).path());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(data);
}

// 창 안의 위젯을 이름으로 찾기 (MainWindow 안쪽은 숨겨져 있어서 objectName으로)
QPushButton* button(QWidget& w, const char* name) { return w.findChild<QPushButton*>(name); }
QString info(QWidget& w) { return w.findChild<QLabel*>("rootInfo")->text(); }  // 사이드바 "감시 중인 폴더"
QString path(QWidget& w) { return w.findChild<QLineEdit*>("pathEdit")->text(); }
QString changesTab(QWidget& w) { return button(w, "segRight")->text(); }  // "변경사항 (N)"
QStringList changed(QWidget& w) {  // 변경사항 목록의 경로들 (안내 줄은 뺌)
    QStringList out;
    auto* list = w.findChild<QListWidget*>("changes");
    for (int i = 0; i < list->count(); ++i)
        if (list->item(i)->data(Qt::UserRole).isValid()) out << list->item(i)->data(Qt::UserRole).toString();
    out.sort();
    return out;
}
bool baselineReady(QWidget& w) { return !info(w).contains("기준 잡는 중"); }

QTreeWidget* tree(FileBrowser& b) { return b.findChild<QTreeWidget*>(); }
QStringList names(FileBrowser& b) {
    QStringList out;
    for (int i = 0; i < tree(b)->topLevelItemCount(); ++i) out << tree(b)->topLevelItem(i)->text(0);
    return out;
}
QTreeWidgetItem* row(FileBrowser& b, const QString& name) {
    for (int i = 0; i < tree(b)->topLevelItemCount(); ++i)
        if (tree(b)->topLevelItem(i)->text(0) == name) return tree(b)->topLevelItem(i);
    return nullptr;
}
}  // namespace

class GuiTest : public QObject {
    Q_OBJECT

private slots:
    // ---------------- 파일 탐색기 목록 ----------------

    void upRowStaysOnTop() {
        QTemporaryDir t;
        put(t.filePath("dir/zz.txt"), "1234567890");
        put(t.filePath("dir/aa.txt"), "1");
        QDir().mkpath(t.filePath("dir/sub"));
        FileBrowser b;
        QVERIFY(b.setFolder(t.filePath("dir")));
        QCOMPARE(names(b), (QStringList{"..", "sub", "aa.txt", "zz.txt"}));  // .. → 폴더 → 파일(이름순)
        tree(b)->sortByColumn(0, Qt::DescendingOrder);
        QCOMPARE(names(b).first(), QString(".."));  // 거꾸로 정렬해도 맨 위
        tree(b)->sortByColumn(1, Qt::AscendingOrder);  // 크기순
        QCOMPARE(names(b).first(), QString(".."));
    }

    void upRowGoesToParent() {
        QTemporaryDir t;
        QDir().mkpath(t.filePath("dir"));
        FileBrowser b;
        b.setFolder(t.filePath("dir"));
        QSignalSpy spy(&b, &FileBrowser::folderActivated);
        emit tree(b)->itemActivated(row(b, ".."), 0);  // 두 번 누르기와 같음
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toString(), QDir(t.path()).canonicalPath());
    }

    void mouseBackButtonGoesToParent() {
        QTemporaryDir t;
        QDir().mkpath(t.filePath("dir"));
        FileBrowser b;
        b.setFolder(t.filePath("dir"));
        QSignalSpy spy(&b, &FileBrowser::folderActivated);
        QMouseEvent press(QEvent::MouseButtonPress, QPointF(5, 5), Qt::BackButton, Qt::BackButton, Qt::NoModifier);
        QApplication::sendEvent(tree(b)->viewport(), &press);
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toString(), QDir(t.path()).canonicalPath());
    }

    void filterKeepsUpRow() {
        QTemporaryDir t;
        put(t.filePath("dir/a.txt"), "a");
        FileBrowser b;
        b.setFolder(t.filePath("dir"));
        QCOMPARE(b.visibleCount(), 1);  // ".."는 세지 않는다
        b.setFilter("없는이름");
        QVERIFY(!row(b, "..")->isHidden());  // 검색해도 ".."는 남는다
        QVERIFY(row(b, "a.txt")->isHidden());
        QCOMPARE(b.visibleCount(), 0);
    }

    void rootHasNoUpRow() {
        FileBrowser b;
        QVERIFY(b.setFolder("/"));
        QVERIFY(!row(b, ".."));
    }

    void marksChangedFiles() {
        QTemporaryDir t;
        put(t.filePath("a.txt"), "a");
        put(t.filePath("sub/b.txt"), "b");
        put(t.filePath("new.txt"), "n");
        FileBrowser b;
        b.setFolder(t.path());
        const QString root = QDir(t.path()).canonicalPath();
        b.setMarks(root, {{"a.txt", 'M'}, {"new.txt", 'A'}, {"sub/b.txt", 'M'}});
        QCOMPARE(row(b, "a.txt")->text(3), QString("고쳐짐"));
        QCOMPARE(row(b, "new.txt")->text(3), QString("새로 생김"));
        QCOMPARE(row(b, "sub")->text(3), QString("안에 바뀐 것"));
        QCOMPARE(row(b, "..")->text(3), QString());  // ".."에는 표시 안 함
    }

    // ---------------- 감시 대상 고르기 ----------------

    void firstFolderIsWatched() {
        QTemporaryDir t;
        const QString r = QDir(t.path()).canonicalPath();
        put(r + "/a.txt", "a");
        MainWindow w;
        w.show();
        w.navigate(r);
        QTRY_VERIFY(baselineReady(w));
        QVERIFY(info(w).contains("● 감시 중"));
        QVERIFY(info(w).contains(r));
        QCOMPARE(button(w, "watch")->text(), QString("감시 중지"));
        QVERIFY(!button(w, "switchWatch")->isVisible());
    }

    void goingOutsideKeepsWatch() {
        QTemporaryDir t;
        const QString top = QDir(t.path()).canonicalPath(), r = top + "/proj";
        QDir().mkpath(r);
        MainWindow w;
        w.show();
        w.navigate(r);
        QTRY_VERIFY(baselineReady(w));
        w.navigate(top);  // 상위 폴더 (감시 밖)
        QCOMPARE(path(w), top);
        QVERIFY(info(w).contains(r));  // 감시는 그대로
        QVERIFY(info(w).contains("감시 밖"));
        QCOMPARE(button(w, "watch")->text(), QString("감시 중지"));
        QVERIFY(button(w, "switchWatch")->isVisible());

        button(w, "switchWatch")->click();  // 이 폴더 감시하기 → 상위로 옮김
        QTRY_VERIFY(baselineReady(w));
        QVERIFY(info(w).contains(top));
        QVERIFY(!info(w).contains(r));
        QVERIFY(!button(w, "switchWatch")->isVisible());
    }

    void subfolderShowsSwitchAndNarrowKeepsChanges() {
        QTemporaryDir t;
        const QString r = QDir(t.path()).canonicalPath();
        QDir().mkpath(r + "/src/deep");
        put(r + "/src/old.txt", "old\n");
        MainWindow w;
        w.show();
        w.navigate(r);
        QTRY_VERIFY(baselineReady(w));

        put(r + "/top.txt", "top\n");       // 밖에 생김 → 좁히면 빠져야 함
        put(r + "/src/new.txt", "new\n");   // 안에 생김 → 좁혀도 남아야 함
        put(r + "/src/old.txt", "old2\n");  // 안에서 고침
        QTRY_COMPARE(changed(w), (QStringList{"src/new.txt", "src/old.txt", "top.txt"}));

        w.navigate(r + "/src");  // 하위 폴더: 감시는 그대로, 버튼은 나타남
        QVERIFY(info(w).contains("감시 안쪽"));
        QVERIFY(button(w, "switchWatch")->isVisible());
        QCOMPARE(changed(w).size(), 3);

        button(w, "switchWatch")->click();  // 좁히기
        QTRY_COMPARE(changed(w), (QStringList{"new.txt", "old.txt"}));
        QVERIFY(info(w).contains(r + "/src"));
        QVERIFY(!button(w, "switchWatch")->isVisible());
        QCOMPARE(changesTab(w), QString("변경사항 (2)"));

        put(r + "/src/deep/more.txt", "m\n");  // 좁힌 뒤에도 잘 잡힌다 (deep/ 폴더는 원래 있던 것)
        QTRY_COMPARE(changed(w), (QStringList{"deep/more.txt", "new.txt", "old.txt"}));
    }

    void stopThenStartResumesSameFolder() {
        QTemporaryDir t;
        const QString top = QDir(t.path()).canonicalPath(), r = top + "/proj";
        QDir().mkpath(r);
        MainWindow w;
        w.show();
        w.navigate(r);
        QTRY_VERIFY(baselineReady(w));

        button(w, "watch")->click();  // 중지
        QCOMPARE(button(w, "watch")->text(), QString("감시 시작"));
        QVERIFY(info(w).contains("● 쉬는 중"));
        put(r + "/while_paused.txt", "p");  // 쉬는 동안 바뀐 것

        w.navigate(top);  // 밖으로 나가도 저절로 켜지지 않는다
        QCOMPARE(button(w, "watch")->text(), QString("감시 시작"));
        QVERIFY(info(w).contains(r));

        button(w, "watch")->click();  // 시작 = 원래 폴더 이어서 (밖에서 눌러도)
        QCOMPARE(button(w, "watch")->text(), QString("감시 중지"));
        QVERIFY(info(w).contains(r));
        QTRY_VERIFY(changed(w).contains("while_paused.txt"));  // 쉬는 동안 바뀐 것도 반영
    }

    void upButtonInsideWatch() {
        QTemporaryDir t;
        const QString r = QDir(t.path()).canonicalPath();
        QDir().mkpath(r + "/a/b");
        MainWindow w;
        w.show();
        w.navigate(r);
        QTRY_VERIFY(baselineReady(w));
        w.navigate(r + "/a/b");
        for (auto* b : w.findChildren<QPushButton*>())
            if (b->text() == "위로") b->click();
        QCOMPARE(path(w), r + "/a");
        QVERIFY(info(w).contains(r));  // 감시 폴더 안이라 그대로
    }

    // ---------------- 빼고 보는(무거운) 폴더 ----------------

    void excludedDialogAndWatchAlso() {
        QTemporaryDir t;
        const QString r = QDir(t.path()).canonicalPath();
        put(r + "/main.c", "int main(){}\n");
        put(r + "/.git/HEAD", "ref\n");
        put(r + "/node_modules/pkg/index.js", "x\n");
        MainWindow w;
        w.show();
        w.navigate(r);
        QTRY_VERIFY(baselineReady(w));
        QVERIFY(info(w).contains("무거운 폴더 2개"));

        put(r + "/node_modules/pkg/index.js", "changed\n");  // 빼고 보는 곳: 변경사항에 안 나온다
        QTest::qWait(800);
        QVERIFY(changed(w).isEmpty());

        // 링크를 누르면 목록 창 → node_modules 줄의 "이 폴더도 감시하기"
        QStringList rows;
        bool clicked = false;
        QTimer::singleShot(300, [&] {
            auto* d = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!d) return;
            auto* list = d->findChild<QListWidget*>();
            for (int i = 0; i < list->count(); ++i) {
                QWidget* rw = list->itemWidget(list->item(i));
                if (!rw) continue;
                QString text = rw->findChild<QLabel*>()->text();
                rows << text.section("</b>", 0, 0).remove("<b>");
                if (text.startsWith("<b>node_modules</b>")) {
                    auto* b = rw->findChild<QPushButton*>();
                    b->click();
                    clicked = b->text() == "감시 중" && !b->isEnabled();
                }
            }
            d->accept();
        });
        emit w.findChild<QLabel*>("rootInfo")->linkActivated("excluded");
        rows.sort();
        QCOMPARE(rows, (QStringList{".git", "node_modules"}));
        QVERIFY(clicked);

        QTRY_VERIFY(info(w).contains("무거운 폴더 1개"));
        QVERIFY(info(w).contains("다시 넣은 폴더 1개"));
        QTRY_VERIFY(baselineReady(w));
        QVERIFY(changed(w).isEmpty());  // 다시 넣어도 안에 있던 파일이 "새로 생김"으로 나오지 않는다

        put(r + "/node_modules/pkg/index.js", "changed again\n");  // 이제는 잡힌다
        QTRY_COMPARE(changed(w), (QStringList{"node_modules/pkg/index.js"}));
    }
};

QTEST_MAIN(GuiTest)
#include "gui_test.moc"
