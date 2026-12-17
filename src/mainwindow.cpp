#include <QAction>
#include <QApplication>
#include <QAudioOutput>
#include <QCloseEvent>
#include <QDir>
#include <QDirIterator>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHash>
#include <QLabel>
#include <QListWidget>
#include <QMediaPlayer>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QSet>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QStyle>
#include <QToolBar>
#include <QToolButton>
#include <QUrl>

#include <algorithm>

#include "mainwindow.h"

using Playlist::Direction;
using Playlist::Entry;
using Playlist::SortMode;

static const QStringList audioPatterns = { "*.mp3", "*.flac", "*.ogg", "*.opus", "*.m4a", "*.aac", "*.wav" };
static const QStringList playlistPatterns = { "*.m3u", "*.m3u8" };

// list items hold the absolute path in Qt::UserRole
static const int missingRole = Qt::UserRole + 1;

static bool isPlaylist(const QString &path)
{
	return QDir::match(playlistPatterns, QFileInfo(path).fileName());
}

// the selected item, if exactly one existing file is selected
static QListWidgetItem *playableItem(const QListWidget *list)
{
	const QList<QListWidgetItem *> selected = list->selectedItems();
	if (selected.size() != 1 || selected.first()->data(missingRole).toBool())
		return nullptr;
	return selected.first();
}

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent)
{
	setCurrentFile(QString());
	setAcceptDrops(true);

	openAction = new QAction(QIcon::fromTheme("document-open"), tr("&Open…"), this);
	openAction->setShortcut(QKeySequence::Open);
	connect(openAction, &QAction::triggered, this, &MainWindow::open);

	addAction = new QAction(QIcon::fromTheme("list-add"), tr("&Add files…"), this);
	addAction->setShortcut(Qt::Key_Insert);
	connect(addAction, &QAction::triggered, this, &MainWindow::addFiles);

	removeAction = new QAction(QIcon::fromTheme("list-remove"), tr("&Remove selected"), this);
	removeAction->setShortcut(QKeySequence::Delete);
	connect(removeAction, &QAction::triggered, this, &MainWindow::removeSelected);

	clearAction = new QAction(QIcon::fromTheme("edit-clear"), tr("C&lear"), this);
	connect(clearAction, &QAction::triggered, this, &MainWindow::clear);

	moveUpAction = new QAction(QIcon::fromTheme("go-up"), tr("Move &up"), this);
	moveUpAction->setShortcut(Qt::ALT | Qt::Key_Up);
	connect(moveUpAction, &QAction::triggered, this, [this] { moveSelected(Direction::Up); });

	moveDownAction = new QAction(QIcon::fromTheme("go-down"), tr("Move &down"), this);
	moveDownAction->setShortcut(Qt::ALT | Qt::Key_Down);
	connect(moveDownAction, &QAction::triggered, this, [this] { moveSelected(Direction::Down); });

	// the playlist keeps its own order, sorting is done on request
	QMenu *sortMenu = new QMenu(this);
	sortMenu->addAction(tr("By &path"), this, [this] { sort(SortMode::Path); });
	sortMenu->addAction(tr("By &file name"), this, [this] { sort(SortMode::Name); });
	sortAction = new QAction(QIcon::fromTheme("view-sort-ascending"), tr("Sor&t"), this);
	sortAction->setMenu(sortMenu);

	saveAction = new QAction(QIcon::fromTheme("document-save"), tr("&Save"), this);
	saveAction->setShortcut(QKeySequence::Save);
	connect(saveAction, &QAction::triggered, this, &MainWindow::save);

	saveAsAction = new QAction(QIcon::fromTheme("document-save-as"), tr("Save &as…"), this);
	saveAsAction->setShortcut(QKeySequence::SaveAs);
	connect(saveAsAction, &QAction::triggered, this, &MainWindow::saveAs);

	player = new QMediaPlayer(this);
	player->setAudioOutput(new QAudioOutput(player));
	connect(player, &QMediaPlayer::playbackStateChanged, this, &MainWindow::updatePlayback);
	connect(player, &QMediaPlayer::errorOccurred, this, [this](QMediaPlayer::Error, const QString &error) {
		statusBar()->showMessage(tr("Cannot play %1: %2").arg(QFileInfo(player->source().toLocalFile()).fileName(), error), 5000);
		stop();
	});

	// text and icon are set by updatePlayback()
	playAction = new QAction(this);
	connect(playAction, &QAction::triggered, this, &MainWindow::togglePlayback);

	// input-mouse-click-left is a Breeze icon, other themes like Adwaita only have input-mouse
	playOnSelectAction = new QAction(QIcon::fromTheme("input-mouse-click-left", QIcon::fromTheme("input-mouse")),
		tr("Play on &select"), this);
	playOnSelectAction->setCheckable(true);
	playOnSelectAction->setChecked(QSettings().value("playOnSelect", false).toBool());
	connect(playOnSelectAction, &QAction::toggled, this, [](bool checked) {
		QSettings().setValue("playOnSelect", checked);
	});

	QShortcut *stopShortcut = new QShortcut(Qt::Key_Escape, this);
	connect(stopShortcut, &QShortcut::activated, this, &MainWindow::stop);

	QAction *exitAction = new QAction(QIcon::fromTheme("application-exit"), tr("E&xit"), this);
	exitAction->setShortcut(QKeySequence::Quit);
	connect(exitAction, &QAction::triggered, this, &QWidget::close);

	QMenu *fileMenu = menuBar()->addMenu(tr("&File"));
	fileMenu->addAction(openAction);
	fileMenu->addAction(addAction);
	fileMenu->addAction(removeAction);
	fileMenu->addAction(clearAction);
	fileMenu->addSeparator();
	fileMenu->addAction(moveUpAction);
	fileMenu->addAction(moveDownAction);
	fileMenu->addAction(sortAction);
	fileMenu->addSeparator();
	fileMenu->addAction(saveAction);
	fileMenu->addAction(saveAsAction);
	fileMenu->addSeparator();
	fileMenu->addAction(exitAction);

	QMenu *playbackMenu = menuBar()->addMenu(tr("&Playback"));
	playbackMenu->addAction(playAction);
	playbackMenu->addAction(playOnSelectAction);

	QMenu *helpMenu = menuBar()->addMenu("&?");
	helpMenu->addAction(tr("&About…"), this, &MainWindow::about);
	helpMenu->addAction(tr("About &Qt…"), qApp, &QApplication::aboutQt);

	// buttons that don't fit in a narrow window go into the toolbar extension menu
	toolBar = addToolBar(tr("Main toolbar"));
	toolBar->setMovable(false);
	toolBar->setToolButtonStyle(Qt::ToolButtonFollowStyle);
	toolBar->addAction(openAction);
	toolBar->addAction(saveAction);
	toolBar->addAction(saveAsAction);
	toolBar->addSeparator();
	toolBar->addAction(addAction);
	toolBar->addAction(removeAction);
	toolBar->addAction(clearAction);
	toolBar->addSeparator();
	toolBar->addAction(moveUpAction);
	toolBar->addAction(moveDownAction);
	toolBar->addAction(sortAction);
	qobject_cast<QToolButton *>(toolBar->widgetForAction(sortAction))->setPopupMode(QToolButton::InstantPopup);
	toolBar->addSeparator();
	toolBar->addAction(playAction);
	toolBar->addAction(playOnSelectAction);

	list = new QListWidget;
	list->setSelectionMode(QAbstractItemView::ExtendedSelection);
	list->setUniformItemSizes(true);
	list->setFrameShape(QFrame::NoFrame);
	list->setAlternatingRowColors(true);
	// songs can be dragged inside the list, while dropped files go to the window
	list->setDragDropMode(QAbstractItemView::InternalMove);
	list->setDefaultDropAction(Qt::MoveAction);
	connect(list->model(), &QAbstractItemModel::rowsMoved, this, [this] {
		QHash<QString, Entry> byPath;
		for (const Entry &entry : entries)
			byPath.insert(entry.absPath, entry);
		entries.clear();
		for (int i = 0; i < list->count(); i++)
			entries.append(byPath.value(list->item(i)->data(Qt::UserRole).toString()));
		setWindowModified(true);
		updateActions();
	});
	connect(list, &QListWidget::itemSelectionChanged, this, [this] {
		updateActions();
		if (!playOnSelectAction->isChecked())
			return;
		// selecting nothing or more than one song stops the playback
		QListWidgetItem *item = playableItem(list);
		if (!item)
			stop();
		else if (item->data(Qt::UserRole).toString() != playingFile())
			playItem(item);
	});
	// double click or Enter: the playing song is stopped, any other is played
	connect(list, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
		if (item->data(missingRole).toBool())
			return;
		// with play on select the song is already playing after the first click
		if (item->data(Qt::UserRole).toString() != playingFile())
			playItem(item);
		else if (!playOnSelectAction->isChecked())
			stop();
	});
	setCentralWidget(list);

	countLabel = new QLabel;
	statusBar()->addPermanentWidget(countLabel);

	refreshView();
}

void MainWindow::closeEvent(QCloseEvent *event)
{
	if (maybeSave())
		event->accept();
	else
		event->ignore();
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
	QMainWindow::resizeEvent(event);
	fitToolBar();
}

// with text beside icons, the less important buttons lose their text until the toolbar fits
void MainWindow::fitToolBar()
{
	const QList<QAction *> byImportance = { saveAsAction, clearAction, moveDownAction, moveUpAction, playOnSelectAction,
		removeAction, sortAction, addAction, playAction, saveAction, openAction };
	for (QAction *action : byImportance)
		action->setPriority(QAction::NormalPriority);
	for (QAction *action : byImportance) {
		if (toolBar->sizeHint().width() <= width())
			break;
		action->setPriority(QAction::LowPriority);
	}
}

void MainWindow::open()
{
	if (!maybeSave())
		return;

	const QString path = QFileDialog::getOpenFileName(this, tr("Open playlist"), lastDir(),
		tr("Playlists (%1);;All files (*)").arg(playlistPatterns.join(' ')));
	if (path.isEmpty())
		return;
	setLastDir(path);
	openPlaylist(path);
}

void MainWindow::addFiles()
{
	const QStringList files = QFileDialog::getOpenFileNames(this, tr("Add files"), lastDir(),
		tr("Audio files and playlists (%1);;All files (*)").arg((audioPatterns + playlistPatterns).join(' ')));
	if (files.isEmpty())
		return;
	setLastDir(files.first());

	QList<Entry> newEntries;
	for (const QString &file : files)
		collect(file, newEntries);
	merge(newEntries);
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
	const QList<QUrl> urls = event->mimeData()->urls();
	if (std::any_of(urls.cbegin(), urls.cend(), [](const QUrl &url) { return url.isLocalFile(); }))
		event->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *event)
{
	QStringList paths;
	for (const QUrl &url : event->mimeData()->urls())
		if (url.isLocalFile())
			paths.append(url.toLocalFile());
	event->acceptProposedAction();
	openFiles(paths);
}

// used for dropped files and command line arguments
void MainWindow::openFiles(const QStringList &paths)
{
	// a single playlist on an empty window is opened, anything else is merged
	if (paths.size() == 1 && isPlaylist(paths.first()) && entries.isEmpty() && currentFile.isEmpty()) {
		openPlaylist(paths.first());
		return;
	}

	QList<Entry> newEntries;
	for (const QString &path : paths)
		collect(path, newEntries);
	merge(newEntries);
}

void MainWindow::removeSelected()
{
	const QSet<QString> selected = selectedPaths();
	if (selected.isEmpty())
		return;

	// the songs before the first removed one stay, so its row gets the next remaining song
	const auto first = std::find_if(entries.cbegin(), entries.cend(), [&](const Entry &e) { return selected.contains(e.absPath); });
	const qsizetype row = first - entries.cbegin();

	entries.removeIf([&](const Entry &e) { return selected.contains(e.absPath); });
	setWindowModified(true);
	refreshView();

	// select the next song, or the last one, like file managers do; with play on select it starts playing
	if (!entries.isEmpty())
		list->setCurrentItem(list->item(qMin(row, entries.size() - 1)), QItemSelectionModel::ClearAndSelect);
}

void MainWindow::moveSelected(Direction direction)
{
	if (!Playlist::moveEntries(entries, selectedPaths(), direction))
		return;
	setWindowModified(true);
	refreshView();
}

void MainWindow::sort(SortMode mode)
{
	const QList<Entry> old = entries;
	Playlist::sortEntries(entries, mode);
	if (!std::equal(entries.cbegin(), entries.cend(), old.cbegin(), [](const Entry &a, const Entry &b) {
		return a.absPath == b.absPath;
	}))
		setWindowModified(true);
	refreshView();
}

void MainWindow::clear()
{
	if (!maybeSave())
		return;

	entries.clear();
	setCurrentFile(QString());
	setWindowModified(false);
	refreshView();
}

bool MainWindow::save()
{
	if (currentFile.isEmpty())
		return saveAs();
	return writePlaylist(currentFile);
}

bool MainWindow::saveAs()
{
	QFileDialog dialog(this, tr("Save playlist"), currentFile.isEmpty() ? lastDir() : currentFile,
		tr("Playlists (%1)").arg(playlistPatterns.join(' ')));
	dialog.setAcceptMode(QFileDialog::AcceptSave);
	dialog.setDefaultSuffix("m3u");
	if (dialog.exec() != QDialog::Accepted || dialog.selectedFiles().isEmpty())
		return false;

	const QString path = dialog.selectedFiles().first();
	setLastDir(path);
	if (!writePlaylist(path))
		return false;
	setCurrentFile(path);
	return true;
}

void MainWindow::about()
{
	//: %1 is the author name
	const QString author = tr("by %1").arg("Matteo Croce");
	QMessageBox::about(this, tr("About Meu"),
		QString("Meu - M3U Editor Utility<br>%1 <a href=\"https://matteocroce.it/\">https://matteocroce.it/</a>").arg(author));
}

void MainWindow::togglePlayback()
{
	if (!playingFile().isEmpty())
		stop();
	else if (QListWidgetItem *item = playableItem(list))
		playItem(item);
}

void MainWindow::playItem(QListWidgetItem *item)
{
	player->setSource(QUrl::fromLocalFile(item->data(Qt::UserRole).toString()));
	player->play();
}

void MainWindow::stop()
{
	player->stop();
}

// empty when nothing is playing
QString MainWindow::playingFile() const
{
	if (player->playbackState() == QMediaPlayer::StoppedState)
		return QString();
	return player->source().toLocalFile();
}

void MainWindow::openPlaylist(const QString &path)
{
	QList<Entry> newEntries;
	if (!readPlaylist(path, newEntries))
		return;

	stop();
	entries.clear();
	merge(newEntries);
	setCurrentFile(path);
	setWindowModified(false);
	updateActions();
}

bool MainWindow::readPlaylist(const QString &path, QList<Entry> &newEntries)
{
	QString error;
	if (!Playlist::readM3u(path, newEntries, &error)) {
		QMessageBox::warning(this, tr("Error"), tr("Cannot read %1:\n%2").arg(path, error));
		return false;
	}
	return true;
}

// playlists are read, directories are scanned recursively for audio files
void MainWindow::collect(const QString &path, QList<Entry> &newEntries)
{
	if (QFileInfo(path).isDir()) {
		// directories are listed in no particular order
		QList<Entry> found;
		QDirIterator it(path, audioPatterns, QDir::Files, QDirIterator::Subdirectories);
		while (it.hasNext())
			found.append(Playlist::makeEntry(it.next()));
		Playlist::sortEntries(found, SortMode::Path);
		newEntries.append(found);
	} else if (isPlaylist(path)) {
		readPlaylist(path, newEntries);
	} else {
		newEntries.append(Playlist::makeEntry(path));
	}
}

bool MainWindow::writePlaylist(const QString &path)
{
	int skipped = 0;
	QString error;
	if (!Playlist::writeM3u(path, entries, &skipped, &error)) {
		QMessageBox::warning(this, tr("Error"), tr("Cannot save %1:\n%2").arg(path, error));
		return false;
	}

	setWindowModified(false);
	statusBar()->showMessage(tr("Playlist saved to %1").arg(path), 5000);
	if (skipped)
		QMessageBox::information(this, tr("Missing files"),
			tr("%n missing file(s) were not written to the playlist.", nullptr, skipped));

	// files may have disappeared or reappeared since they were added
	for (Entry &entry : entries)
		entry.missing = !QFileInfo::exists(entry.absPath);
	refreshView();
	return true;
}

bool MainWindow::maybeSave()
{
	if (!isWindowModified())
		return true;

	const QMessageBox::StandardButton answer = QMessageBox::warning(this, QApplication::applicationDisplayName(),
		tr("The playlist has been modified.\nDo you want to save your changes?"),
		QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
	if (answer == QMessageBox::Save)
		return save();
	return answer == QMessageBox::Discard;
}

void MainWindow::merge(const QList<Entry> &newEntries)
{
	const int added = Playlist::addEntries(entries, newEntries);
	const int duplicates = newEntries.size() - added;
	const int missing = std::count_if(newEntries.cbegin(), newEntries.cend(), [](const Entry &e) { return e.missing; });
	if (added)
		setWindowModified(true);
	refreshView();

	QStringList messages;
	if (missing)
		messages.append(tr("%n missing file(s) in the playlist", nullptr, missing));
	if (duplicates)
		messages.append(tr("Ignored %n file(s) already in the playlist", nullptr, duplicates));
	statusBar()->showMessage(messages.join(" - "), 5000);
}

void MainWindow::refreshView()
{
	// an empty list not tied to a file has nothing to lose
	if (entries.isEmpty() && currentFile.isEmpty())
		setWindowModified(false);

	// the songs removed from the playlist can't keep playing
	const QString playing = playingFile();
	if (!playing.isEmpty() && std::none_of(entries.cbegin(), entries.cend(), [&](const Entry &e) { return e.absPath == playing; }))
		stop();

	// keep the selection across the rebuild, without notifying it as changed
	QSet<QString> selected;
	for (const QListWidgetItem *item : list->selectedItems())
		selected.insert(item->data(Qt::UserRole).toString());
	const QString current = list->currentItem() ? list->currentItem()->data(Qt::UserRole).toString() : QString();
	int missing = 0;

	const QSignalBlocker blocker(list);
	list->clear();
	for (const Entry &entry : entries) {
		QListWidgetItem *item = new QListWidgetItem(QFileInfo(entry.absPath).fileName(), list);
		item->setData(Qt::UserRole, entry.absPath);
		item->setData(missingRole, entry.missing);
		if (entry.missing) {
			missing++;
			item->setForeground(Qt::red);
			item->setToolTip(tr("Missing file: %1").arg(entry.absPath));
		} else {
			item->setToolTip(entry.absPath);
		}
		item->setSelected(selected.contains(entry.absPath));
		if (entry.absPath == current)
			list->setCurrentItem(item, QItemSelectionModel::NoUpdate);
	}

	QString count = tr("%n song(s)", nullptr, entries.size());
	if (missing)
		count += ' ' + tr("(%n missing)", nullptr, missing);
	countLabel->setText(count);
	updatePlayback();
}

void MainWindow::updateActions()
{
	// an emptied playlist can still be saved over its file
	const bool canSave = !entries.isEmpty() || isWindowModified();
	const QSet<QString> selected = selectedPaths();
	removeAction->setEnabled(!selected.isEmpty());
	clearAction->setEnabled(!entries.isEmpty() || !currentFile.isEmpty());
	saveAction->setEnabled(canSave);
	saveAsAction->setEnabled(canSave);
	playAction->setEnabled(!playingFile().isEmpty() || playableItem(list));

	// moving a copy tells if the selection can move
	QList<Entry> moved = entries;
	moveUpAction->setEnabled(Playlist::moveEntries(moved, selected, Direction::Up));
	moved = entries;
	moveDownAction->setEnabled(Playlist::moveEntries(moved, selected, Direction::Down));
	sortAction->setEnabled(entries.size() > 1);
}

QSet<QString> MainWindow::selectedPaths() const
{
	QSet<QString> paths;
	for (const QListWidgetItem *item : list->selectedItems())
		paths.insert(item->data(Qt::UserRole).toString());
	return paths;
}

// the Play/Stop action and the icon of the playing song follow the player state
void MainWindow::updatePlayback()
{
	const QString playing = playingFile();
	if (playing.isEmpty()) {
		playAction->setIcon(QIcon::fromTheme("media-playback-start"));
		playAction->setText(tr("&Play"));
	} else {
		playAction->setIcon(QIcon::fromTheme("media-playback-stop"));
		playAction->setText(tr("S&top"));
	}

	const QIcon playIcon = QIcon::fromTheme("media-playback-start");
	const QIcon warning = style()->standardIcon(QStyle::SP_MessageBoxWarning);
	for (int i = 0; i < list->count(); i++) {
		QListWidgetItem *item = list->item(i);
		if (item->data(Qt::UserRole).toString() == playing)
			item->setIcon(playIcon);
		else if (item->data(missingRole).toBool())
			item->setIcon(warning);
		else
			item->setIcon(QIcon());
	}

	updateActions();
	// the Play and Stop labels may have different widths
	fitToolBar();
}

void MainWindow::setCurrentFile(const QString &path)
{
	currentFile = path.isEmpty() ? QString() : QFileInfo(path).absoluteFilePath();
	if (currentFile.isEmpty())
		setWindowTitle(QString("%1[*]").arg(QApplication::applicationDisplayName()));
	else
		setWindowTitle(QString("%1[*] - %2").arg(QFileInfo(currentFile).fileName(), QApplication::applicationDisplayName()));
}

QString MainWindow::lastDir() const
{
	return QSettings().value("lastDir", QDir::homePath()).toString();
}

void MainWindow::setLastDir(const QString &path)
{
	QSettings().setValue("lastDir", QFileInfo(path).absolutePath());
}
