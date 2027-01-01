#pragma once

#include <QAbstractButton>
#include <QHash>
#include <QImage>
#include <QList>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QWidget>

class QGridLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QScrollArea;
class QVBoxLayout;

namespace plynth::app {

class BackgroundTask;
class LibraryHost;

// The page shown when no project is open (DESIGN.md section 7.19e). The main column has the heading, the buttons
// to start or open a project and the recent projects as cards with their plan pictures. The right column has the sample projects and plans, the help pages and, at the bottom, the setup
// state, the projects folder and the version. It asks the window to do things through signals and reads the
// recent list from the library host.
class HomeScreen : public QWidget {
    Q_OBJECT
public:
    explicit HomeScreen(LibraryHost& host, QWidget* parent = nullptr);

    // Builds the lists again from the settings, the setup check and the samples folder.
    void refresh();
    // Names the project that is open behind the home screen, or nothing. A button goes back to it.
    void setOpenProject(const QString& name);
    // Reads the recent list again, with the small pictures, without the rest of the page.
    void refreshRecent();
    // Shows that a project is opening: its card says so. An empty folder ends it. The window holds the clicks back.
    void setOpening(const QString& folder);

signals:
    void newProjectRequested();
    void openProjectRequested();
    void openRecentRequested(const QString& folder);
    void openSampleRequested(const QString& imageFile);
    void openSampleProjectRequested(const QString& id);
    void setupRequested();
    void settingsRequested();
    void helpPageRequested(const QString& page);
    void backRequested();

protected:
    void paintEvent(QPaintEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    QWidget* buildSide();
    QWidget* buildMain();
    void fillRecent();
    void fillSide();
    void placeCards();
    void chainTabOrder();
    int cardColumns() const;
    void loadSampleIcons();
    void markOpening();

    LibraryHost& host_;
    QScrollArea* mainScroll_ = nullptr;
    QLineEdit* search_ = nullptr;
    QWidget* recentBody_ = nullptr;
    QGridLayout* recentGrid_ = nullptr;
    // The project cards in list order, or the one empty note, as the grid shows them.
    QList<QWidget*> cards_;
    int shownColumns_ = 0;
    // The folder of the project that is opening, empty when none is.
    QString opening_;
    QPushButton* create_ = nullptr;
    QPushButton* open_ = nullptr;
    // The rows and links of the right column in reading order, for the Tab order.
    QList<QWidget*> sideStops_;
    QPushButton* back_ = nullptr;
    QWidget* helpBox_ = nullptr;
    QVBoxLayout* helpColumn_ = nullptr;
    QWidget* samplesBox_ = nullptr;
    QVBoxLayout* samplesColumn_ = nullptr;
    QLabel* setupMark_ = nullptr;
    QLabel* setupStatus_ = nullptr;
    QLabel* setupPath_ = nullptr;
    QSet<QString> triedThumbs_;
    // Sample pictures shrunk on a worker, by path, size and write time, and the rows that wait for them.
    QHash<QString, QImage> sampleIcons_;
    QMultiHash<QString, QPointer<QAbstractButton>> sampleLinks_;
    BackgroundTask* sampleTask_ = nullptr;
    // Draws the missing small pictures of recent projects on a worker thread.
    BackgroundTask* thumbTask_ = nullptr;
    QPushButton* setupFix_ = nullptr;
    QPushButton* projectsLink_ = nullptr;
    QLabel* versionLabel_ = nullptr;
};

}
