// main.cpp - Qt Virtual Archive Browser (Enhanced)

#include <QtWidgets>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QBuffer>
#include <QImageReader>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QMimeData>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QDebug>

// --- ArchiveHandler base class ---
class ArchiveHandler : public QObject {
    Q_OBJECT
public:
    explicit ArchiveHandler(QObject *parent = nullptr) : QObject(parent) {}
    virtual ~ArchiveHandler() {}
    virtual bool openArchive(const QString &path) = 0;
    virtual QString archivePath() const = 0;
    virtual QStringList listEntries(const QString &prefix = QString()) const = 0;
    virtual bool extractEntryToTemp(const QString &entry, QString &outPath) = 0;
    virtual bool extractEntry(const QString &entry, const QString &destDir) = 0;
    virtual bool extractAll(const QString &destDir) = 0;
    virtual bool addFiles(const QStringList &paths, const QString &destPathInArchive) = 0;
    virtual bool removeEntries(const QStringList &entries) = 0;
    virtual void setPassword(const QString &pw) = 0;
};

// --- CLI fallback ArchiveHandler implementation ---
// --- CLI fallback ArchiveHandler implementation ---
class CliArchiveHandler : public ArchiveHandler {
public:
    CliArchiveHandler(QObject *parent = nullptr) : ArchiveHandler(parent) {}
    ~CliArchiveHandler() override {}

    bool openArchive(const QString &path) override {
        m_archive = path;
        return QFile::exists(path);
    }
    QString archivePath() const override { return m_archive; }

    QStringList listEntries(const QString &prefix = QString()) const override {
        QStringList entries;
        QProcess p;
        QStringList args;
        args << "-Z" << "-1" << m_archive;
        if (!m_password.isEmpty()) {
            args.prepend(m_password);
            args.prepend("-P");
        }
        p.start("unzip", args);
        p.waitForFinished(3000);

        QByteArray out = p.readAllStandardOutput();
        QTextStream ts(out);
        while (!ts.atEnd()) {
            QString line = ts.readLine().trimmed();
            // Normalize backslashes to forward slashes for cross-platform consistency
            line.replace('\\', '/');
            if (!line.isEmpty()) {
                if (prefix.isEmpty() || line.startsWith(prefix)) entries << line;
            }
        }
        return entries;
    }

    bool extractEntryToTemp(const QString &entry, QString &outPath) override {
        QString persistentTmp = QDir::temp().filePath(
            QString("qt_arch_tmp_%1").arg(QUuid::createUuid().toString())
        );
        QDir().mkpath(persistentTmp);

        // Try direct extraction first.
        // Also try entry/* because folders may not have explicit dir entries.
        QProcess p;
        QStringList args;
        if (!m_password.isEmpty()) args << "-P" << m_password;
        args << "-o" << m_archive << entry << entry + "/*" << "-d" << persistentTmp;

        p.start("unzip", args);
        p.waitForFinished(-1);

        QString candidate = QDir(persistentTmp).filePath(entry);

        // Fallback: extract everything, then locate the requested entry.
        if (!QFileInfo(candidate).exists()) {
            QProcess p2;
            QStringList args2;
            if (!m_password.isEmpty()) args2 << "-P" << m_password;
            args2 << "-o" << m_archive << "-d" << persistentTmp;

            p2.start("unzip", args2);
            p2.waitForFinished(-1);
        }

        if (QFileInfo(candidate).exists()) {
            outPath = candidate;
            return true;
        }

        qDebug() << "extractEntryToTemp failed for:" << entry;
        qDebug() << "unzip error:" << p.readAllStandardError();
        return false;
    }

    bool extractEntry(const QString &entry, const QString &destDir) override {
        QTemporaryDir tmp;
        if (!tmp.isValid()) return false;

        // Try targeted extraction first.
        QProcess p;
        QStringList args;
        if (!m_password.isEmpty()) args << "-P" << m_password;
        args << "-o" << m_archive << entry << entry + "/*" << "-d" << tmp.path();

        p.start("unzip", args);
        p.waitForFinished(-1);

        QString src = QDir(tmp.path()).filePath(entry);

        // Fallback: extract the whole archive, then copy out the requested entry.
        if (!QFileInfo(src).exists()) {
            QProcess p2;
            QStringList args2;
            if (!m_password.isEmpty()) args2 << "-P" << m_password;
            args2 << "-o" << m_archive << "-d" << tmp.path();

            p2.start("unzip", args2);
            p2.waitForFinished(-1);
        }

        if (!QFileInfo(src).exists()) {
            qDebug() << "extractEntry failed for:" << entry;
            qDebug() << "unzip error:" << p.readAllStandardError();
            return false;
        }

        QDir().mkpath(destDir);

        // Extract using only the final name.
        // Example:
        //   entry = "folder/subfolder/file.zip"
        //   saves as: destDir/file.zip
        //
        //   entry = "folder/subfolder"
        //   saves as: destDir/subfolder
        QString dst = QDir(destDir).filePath(QFileInfo(entry).fileName());

        // Remove existing destination if present.
        QFileInfo dstInfo(dst);
        if (dstInfo.exists()) {
            if (dstInfo.isDir()) {
                QDir(dst).removeRecursively();
            } else {
                QFile::remove(dst);
            }
        }

        if (QFileInfo(src).isDir()) {
            copyDirectoryRecursive(src, dst);
            return true;
        }

        return QFile::copy(src, dst);
    }

    bool extractAll(const QString &destDir) override {
        QDir().mkpath(destDir);

        QProcess p;
        QStringList args;
        if (!m_password.isEmpty()) args << "-P" << m_password;
        args << "-o" << m_archive << "-d" << destDir;

        p.start("unzip", args);
        p.waitForFinished(-1);

        if (p.exitCode() != 0) {
            qDebug() << "extractAll failed:" << p.readAllStandardError();
            return false;
        }

        return true;
    }

    bool addFiles(const QStringList &paths, const QString &destPathInArchive) override {
        QTemporaryDir tmpDir;
        if (!tmpDir.isValid()) return false;

        // Strategy: Build the EXACT tree we want inside tmpDir, then zip the top level.
        // This prevents zip from stripping directory names or failing on relative paths.
        QString baseDir = tmpDir.path();
        if (!destPathInArchive.isEmpty()) {
            baseDir = QDir(tmpDir.path()).filePath(destPathInArchive);
            QDir().mkpath(baseDir);
        }

        for (const QString &p : paths) {
            QFileInfo fi(p);
            QString destAbs = QDir(baseDir).filePath(fi.fileName());

            if (fi.isDir()) {
                copyDirectoryRecursive(p, destAbs);
            } else {
                QFile::copy(p, destAbs);
            }
        }

        // Get the top-level entries of our temporary structure to pass to zip
        QDir tmpDirObj(tmpDir.path());
        QStringList topLevelEntries = tmpDirObj.entryList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot);

        if (topLevelEntries.isEmpty()) return true;

        QProcess p;
        p.setWorkingDirectory(tmpDir.path());
        QStringList args;
        if (!m_password.isEmpty()) { args << "-P" << m_password; }
        args << "-r" << m_archive;
        args += topLevelEntries;

        p.start("zip", args);
        p.waitForFinished(-1);

        if (p.exitCode() != 0) {
            qDebug() << "Zip add failed:" << p.readAllStandardError();
            qDebug() << "Command was: zip" << args.join(" ");
            qDebug() << "Working dir:" << tmpDir.path();
            return false;
        }
        return true;
    }

    bool removeEntries(const QStringList &entries) override {
        if (entries.isEmpty()) return true;
        QStringList args;
        if (!m_password.isEmpty()) { args << "-P" << m_password; }
        args << "-d" << m_archive;
        args += entries;

        QProcess p;
        p.start("zip", args);
        p.waitForFinished(-1);
        if (p.exitCode() != 0) qDebug() << "Zip delete failed:" << p.readAllStandardError();
        return p.exitCode() == 0;
    }

    void setPassword(const QString &pw) override { m_password = pw; }

private:
    static void copyDirectoryRecursive(const QString &src, const QString &dst) {
        QDir srcDir(src);
        if (!srcDir.exists()) return;
        QDir().mkpath(dst);

        QStringList entries = srcDir.entryList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot);
        if (entries.isEmpty()) {
            // ZIP format doesn't support empty directories; add a placeholder so the structure is preserved
            QFile placeholder(QDir(dst).filePath(".placeholder"));
            if (placeholder.open(QIODevice::WriteOnly)) {
                placeholder.close();
            }
            return;
        }

        for (const QString &entry : entries) {
            QString srcPath = srcDir.filePath(entry);
            QString dstPath = QDir(dst).filePath(entry);
            if (QFileInfo(srcPath).isDir()) {
                copyDirectoryRecursive(srcPath, dstPath);
            } else {
                QFile::copy(srcPath, dstPath);
            }
        }
    }

    QString m_archive;
    QString m_password;
};

// --- Archive model ---
struct ArchiveItem {
    enum class NodeType { File, Folder, ArchiveFolder };
    QString name;
    NodeType type = NodeType::File;
    ArchiveItem *parent = nullptr;
    QList<ArchiveItem*> children;
    QString fullPathInArchive;
    bool childrenPopulated = false;
};

class ArchiveModel : public QAbstractItemModel {
    Q_OBJECT
public:
    ArchiveModel(QObject *parent = nullptr) : QAbstractItemModel(parent) {
        root = new ArchiveItem();
        root->name = "/";
        root->type = ArchiveItem::NodeType::Folder;
    }
    ~ArchiveModel() override { clear(); delete root; }

    void clear() {
        beginResetModel();
        qDeleteAll(root->children);
        root->children.clear();
        endResetModel();
    }

    void populateFromList(const QStringList &entries, const QString &prefix = QString(), ArchiveItem *parentNode = nullptr) {
        if (!parentNode) parentNode = root;
        for (const QString &e : entries) {
            if (!prefix.isEmpty() && !e.startsWith(prefix)) continue;
            QString rel = prefix.isEmpty() ? e : e.mid(prefix.length());
            QStringList parts = rel.split('/', QString::SkipEmptyParts);
            ArchiveItem *cur = parentNode;
            QString accum = prefix;
            for (int i = 0; i < parts.size(); ++i) {
                QString part = parts[i];
                bool found = false;
                for (ArchiveItem *ch : cur->children) {
                    if (ch->name == part) { cur = ch; found = true; break; }
                }
                if (!found) {
                    ArchiveItem *it = new ArchiveItem();
                    it->name = part;
                    it->parent = cur;
                    accum = accum.isEmpty() ? part : accum + "/" + part;
                    it->fullPathInArchive = accum;
                    it->type = (i < parts.size() - 1 || e.endsWith('/'))
                               ? ArchiveItem::NodeType::Folder
                               : (part.endsWith(".vfsarc", Qt::CaseInsensitive) ? ArchiveItem::NodeType::ArchiveFolder : ArchiveItem::NodeType::File);
                    cur->children << it;
                    cur = it;
                }
            }
        }
    }

    QModelIndex index(int row, int column, const QModelIndex &parent = QModelIndex()) const override {
        if (!hasIndex(row, column, parent)) return QModelIndex();
        ArchiveItem *pItem = itemFromIndex(parent);
        ArchiveItem *child = pItem->children.value(row, nullptr);
        if (child) return createIndex(row, column, child);
        return QModelIndex();
    }

    QModelIndex parent(const QModelIndex &index) const override {
        if (!index.isValid()) return QModelIndex();
        ArchiveItem *it = static_cast<ArchiveItem*>(index.internalPointer());
        ArchiveItem *p = it ? it->parent : nullptr;
        if (!p || p == root) return QModelIndex();
        ArchiveItem *gp = p->parent;
        int row = gp ? gp->children.indexOf(p) : 0;
        return createIndex(row, 0, p);
    }

    int rowCount(const QModelIndex &parent = QModelIndex()) const override {
        ArchiveItem *pItem = itemFromIndex(parent);
        return pItem ? pItem->children.count() : 0;
    }

    int columnCount(const QModelIndex &) const override { return 1; }

    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override {
        if (!index.isValid()) return {};
        ArchiveItem *it = static_cast<ArchiveItem*>(index.internalPointer());
        if (role == Qt::DisplayRole) return it->name;
        if (role == Qt::DecorationRole) {
            switch(it->type) {
                case ArchiveItem::NodeType::Folder:
                    return QApplication::style()->standardIcon(QStyle::SP_DirIcon);
                case ArchiveItem::NodeType::ArchiveFolder:
                    return QIcon::fromTheme("package-x-generic");
                case ArchiveItem::NodeType::File:
                default:
                    return QApplication::style()->standardIcon(QStyle::SP_FileIcon);
            }
        }
        return {};
    }

    Qt::ItemFlags flags(const QModelIndex &index) const override {
        Qt::ItemFlags defaultFlags = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
        if (index.isValid()) {
            ArchiveItem *it = static_cast<ArchiveItem*>(index.internalPointer());
            if (it->type == ArchiveItem::NodeType::Folder || it->type == ArchiveItem::NodeType::ArchiveFolder) {
                return defaultFlags | Qt::ItemIsDropEnabled;
            }
        } else {
            return defaultFlags | Qt::ItemIsDropEnabled; // Allow dropping on root
        }
        return defaultFlags;
    }

    QString pathForIndex(const QModelIndex &idx) const {
        if (!idx.isValid()) return QString();
        ArchiveItem *it = static_cast<ArchiveItem*>(idx.internalPointer());
        return it->fullPathInArchive;
    }

private:
    ArchiveItem *itemFromIndex(const QModelIndex &index) const {
        if (!index.isValid()) return root;
        return static_cast<ArchiveItem*>(index.internalPointer());
    }
    ArchiveItem *root;
};

// --- Metadata struct ---
struct ArchiveMetadata {
    QString version;
    QString created;
    QStringList tags;
};

static ArchiveMetadata loadMetadata(ArchiveHandler *backend) {
    ArchiveMetadata meta;
    QString tmpPath;
    if (backend->extractEntryToTemp(".manifest.json", tmpPath)) {
        QFile f(tmpPath);
        if (f.open(QIODevice::ReadOnly)) {
            auto doc = QJsonDocument::fromJson(f.readAll());
            QJsonObject o = doc.object();
            meta.version = o.value("version").toString("1.0");
            meta.created = o.value("created").toString();
            for (auto t : o.value("tags").toArray()) meta.tags << t.toString();
        }
    } else {
        meta.version = "1.0";
        meta.created = QDateTime::currentDateTime().toString(Qt::ISODate);
        meta.tags = QStringList() << "new";
        QJsonObject o{{"version", meta.version}, {"created", meta.created}, {"tags", QJsonArray::fromStringList(meta.tags)}};
        QTemporaryFile tmp;
        tmp.open();
        tmp.write(QJsonDocument(o).toJson());
        tmp.flush();
        backend->addFiles({tmp.fileName()}, "");
    }
    return meta;
}

// --- Custom TreeView for Drag & Drop ---
class ArchiveTreeView : public QTreeView {
    Q_OBJECT
public:
    ArchiveTreeView(QWidget *parent = nullptr) : QTreeView(parent) {
        setAcceptDrops(true);
        setDropIndicatorShown(true);
    }
protected:
    void dragEnterEvent(QDragEnterEvent *event) override {
        if (event->mimeData()->hasUrls()) {
            event->acceptProposedAction();
        } else {
            QTreeView::dragEnterEvent(event);
        }
    }
    void dragMoveEvent(QDragMoveEvent *event) override {
        if (event->mimeData()->hasUrls()) {
            event->acceptProposedAction();
        } else {
            QTreeView::dragMoveEvent(event);
        }
    }
    void dropEvent(QDropEvent *event) override {
        if (event->mimeData()->hasUrls()) {
            QModelIndex idx = indexAt(event->pos());
            emit urlsDropped(event->mimeData()->urls(), idx);
            event->acceptProposedAction();
        } else {
            QTreeView::dropEvent(event);
        }
    }
signals:
    void urlsDropped(const QList<QUrl> &urls, const QModelIndex &target);
};

// --- MainWindow ---
class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow() {
        setWindowTitle("Qt Virtual Archive Browser");
        resize(1100, 650);

        fsModel = new QFileSystemModel(this);
      //  fsModel->setRootPath(QDir::rootPath());
                fsModel->setRootPath(QApplication::applicationDirPath());
        fsView = new QTreeView;
        fsView->setModel(fsModel);
        for (int i = 1; i < fsModel->columnCount(); ++i) fsView->hideColumn(i);
        fsView->setHeaderHidden(true);
        fsView->setDragEnabled(true); // Enable drag from local file system

        archiveModel = new ArchiveModel(this);
        archiveView = new ArchiveTreeView; // Use custom tree view
        archiveView->setModel(archiveModel);
        archiveView->setHeaderHidden(true);
        archiveView->setContextMenuPolicy(Qt::CustomContextMenu);

        connect(archiveView, &QTreeView::doubleClicked, this, &MainWindow::onArchiveDoubleClicked);
        connect(archiveView, &QTreeView::customContextMenuRequested, this, &MainWindow::onArchiveContextMenu);
        connect(archiveView, &QTreeView::expanded, this, &MainWindow::onArchiveExpanded);
        connect(archiveView, &ArchiveTreeView::urlsDropped, this, &MainWindow::onUrlsDropped);

        QToolBar *tb = addToolBar("main");
        QAction *openAct = tb->addAction(style()->standardIcon(QStyle::SP_DialogOpenButton), "Open .vfsarc");
        connect(openAct, &QAction::triggered, this, &MainWindow::onOpenArchive);

        splitter = new QSplitter;
        splitter->addWidget(fsView);
        splitter->addWidget(archiveView);
        splitter->setStretchFactor(0, 1);
        splitter->setStretchFactor(1, 1);
        setCentralWidget(splitter);

        metaDock = new QDockWidget("Metadata", this);
        metadataView = new QTextEdit;
        metadataView->setReadOnly(true);
        metaDock->setWidget(metadataView);
        addDockWidget(Qt::RightDockWidgetArea, metaDock);

        status = statusBar();

        backend = new CliArchiveHandler(this);

        passwordCache = QMap<QString, QString>();
        globalPasswords = QStringList();

        status->showMessage("Ready");
    }

private slots:
    void onOpenArchive() {
        QString file = QFileDialog::getOpenFileName(this, "Open archive", QDir::homePath(), "Virtual Archives (*.vfsarc);;ZIP Archives (*.zip);;All Files (*)");
        if (file.isEmpty()) return;
        if (!backend->openArchive(file)) {
            QMessageBox::warning(this, "Open failed", "Could not open archive: " + file);
            return;
        }
        currentArchive = file;
        attemptPasswordAndLoadArchive(backend, file);
    }

    void onArchiveExpanded(const QModelIndex &idx) {
        if (!idx.isValid()) return;
        ArchiveItem *it = static_cast<ArchiveItem*>(idx.internalPointer());
        if (!it || it->childrenPopulated) return;

        QString prefix = it->fullPathInArchive;
        if (!prefix.endsWith("/")) prefix += "/";

        QStringList entries = backend->listEntries(prefix);
        archiveModel->populateFromList(entries, prefix, it);
        it->childrenPopulated = true;
        archiveModel->layoutChanged();
    }

    void onArchiveDoubleClicked(const QModelIndex &idx) {
        if (!idx.isValid()) return;
        ArchiveItem *it = static_cast<ArchiveItem*>(idx.internalPointer());
        QString entry = archiveModel->pathForIndex(idx);
        if (it->type == ArchiveItem::NodeType::ArchiveFolder) {
            QString tmp;
            if (!backend->extractEntryToTemp(entry, tmp)) {
                if (!tryPasswordsForEntryAndExtract(entry, tmp)) {
                    promptPasswordForArchiveAndLoad(entry);
                    return;
                }
            }
            CliArchiveHandler *nested = new CliArchiveHandler(this);
            if (nested->openArchive(tmp)) {
                archiveStack << QFileInfo(currentArchive).fileName() + ":" + entry;
                updateStatusBar();
                delete backend;
                backend = nested;
                currentArchive = tmp;
                reloadArchive();
            }
            return;
        }
        QString tmpPath;
        if (backend->extractEntryToTemp(entry, tmpPath)) previewFile(tmpPath);
    }

    void onUrlsDropped(const QList<QUrl> &urls, const QModelIndex &target) {
        QStringList localPaths;
        for (const QUrl &url : urls) {
            if (url.isLocalFile()) localPaths << url.toLocalFile();
        }
        if (localPaths.isEmpty()) return;

        QString destPath = "";
        if (target.isValid()) {
            ArchiveItem *it = static_cast<ArchiveItem*>(target.internalPointer());
            if (it->type == ArchiveItem::NodeType::Folder) destPath = it->fullPathInArchive;
            else if (it->parent) destPath = it->parent->fullPathInArchive;
        }

        if (backend->addFiles(localPaths, destPath)) {
            reloadArchive();
            status->showMessage("Added items via drag & drop.");
        } else {
            QMessageBox::warning(this, "Error", "Failed to add dropped items.");
        }
    }

    void onArchiveContextMenu(const QPoint &pos) {
        QModelIndex idx = archiveView->indexAt(pos);

        QMenu menu(this);
        QAction *addFilesAct = menu.addAction(QIcon::fromTheme("list-add"), "Add Files...");
        QAction *addFolderAct = menu.addAction(QIcon::fromTheme("folder-new"), "Add Folder...");
        menu.addSeparator();
        QAction *extractAct = menu.addAction(QIcon::fromTheme("document-save"), "Extract...");
        QAction *removeAct = menu.addAction(QIcon::fromTheme("edit-delete"), "Remove");
        QAction *renameAct = menu.addAction(QIcon::fromTheme("edit-rename"), "Rename...");
        menu.addSeparator();
        QAction *showMetaAct = menu.addAction("Show Metadata");

        bool hasSelection = idx.isValid();
        extractAct->setEnabled(hasSelection);
        removeAct->setEnabled(hasSelection);
        renameAct->setEnabled(hasSelection);
        showMetaAct->setEnabled(hasSelection);

        QAction *selected = menu.exec(archiveView->viewport()->mapToGlobal(pos));
        if (!selected) return;

        if (selected == addFilesAct) {
            QStringList files = QFileDialog::getOpenFileNames(this, "Select Files to Add");
            if (!files.isEmpty()) {
                QString destPath = "";
                if (hasSelection) {
                    ArchiveItem *it = static_cast<ArchiveItem*>(idx.internalPointer());
                    if (it->type == ArchiveItem::NodeType::Folder) destPath = it->fullPathInArchive;
                    else if (it->parent) destPath = it->parent->fullPathInArchive;
                }
                if (backend->addFiles(files, destPath)) {
                    reloadArchive();
                    status->showMessage("Added files successfully.");
                } else {
                    QMessageBox::warning(this, "Error", "Failed to add files.");
                }
            }
        } else if (selected == addFolderAct) {
            bool ok;
            QString name = QInputDialog::getText(this, "New Folder", "Folder Name:", QLineEdit::Normal, QString(), &ok);
            if (ok && !name.isEmpty()) {
                QString destPath = "";
                if (hasSelection) {
                    ArchiveItem *it = static_cast<ArchiveItem*>(idx.internalPointer());
                    if (it->type == ArchiveItem::NodeType::Folder) destPath = it->fullPathInArchive;
                    else if (it->parent) destPath = it->parent->fullPathInArchive;
                }

                // Create placeholder file to represent empty folder
                QTemporaryDir tmpDir;
                QString placeHolderPath = tmpDir.filePath(".placeholder");
                QFile f(placeHolderPath);
                f.open(QIODevice::WriteOnly);
                f.close();

                QString destRel = destPath.isEmpty() ? name : (destPath + "/" + name);

                if (backend->addFiles({placeHolderPath}, destRel)) {
                    reloadArchive();
                    status->showMessage("Added folder: " + name);
                } else {
                    QMessageBox::warning(this, "Error", "Failed to add folder.");
                }
            }
        } else if (selected == extractAct) {
            ArchiveItem *it = static_cast<ArchiveItem*>(idx.internalPointer());
            QString entry = archiveModel->pathForIndex(idx);
            QString saveDir = QFileDialog::getExistingDirectory(this, "Extract to...");
            if (!saveDir.isEmpty()) {
                QString destPath = saveDir + "/" + it->name;
                if (it->type == ArchiveItem::NodeType::File || it->type == ArchiveItem::NodeType::ArchiveFolder) {
                    QString tmp;
                    if (backend->extractEntryToTemp(entry, tmp)) {
                        QFile::copy(tmp, destPath);
                        status->showMessage("Extracted " + it->name);
                    } else {
                        QMessageBox::warning(this, "Error", "Failed to extract.");
                    }
                } else if (it->type == ArchiveItem::NodeType::Folder) {
                    if (backend->extractEntry(entry, destPath)) {
                        status->showMessage("Extracted folder " + it->name);
                    } else {
                        QMessageBox::warning(this, "Error", "Failed to extract folder.");
                    }
                }
            }
        } else if (selected == removeAct) {
            ArchiveItem *it = static_cast<ArchiveItem*>(idx.internalPointer());
            QStringList toRemove;
            collectPathsRecursively(it, toRemove);

            bool ok = backend->removeEntries(toRemove);
            if (ok) {
                reloadArchive();
                status->showMessage("Removed selected entry/entries.");
            } else {
                QMessageBox::warning(this, "Error", "Failed to remove entries.");
            }
        } else if (selected == renameAct) {
            QMessageBox::information(this, "Rename", "Renaming is not yet fully implemented in this CLI backend demo.");
        } else if (selected == showMetaAct) {
            QMessageBox::information(this, "Archive Metadata", metadataView->toPlainText());
        }
    }

private:
    void collectPathsRecursively(ArchiveItem *node, QStringList &out) {
        if (!node) return;
        out << node->fullPathInArchive;
        if (node->type == ArchiveItem::NodeType::Folder) {
            for (ArchiveItem *ch : node->children) collectPathsRecursively(ch, out);
        }
    }

    void attemptPasswordAndLoadArchive(ArchiveHandler *handler, const QString &archivePath) {
        if (passwordCache.contains(archivePath)) {
            handler->setPassword(passwordCache[archivePath]);
            QStringList entries = handler->listEntries();
            if (!entries.isEmpty()) { loadArchiveEntries(entries, archivePath); return; }
        }
        for (const QString &pw : globalPasswords) {
            handler->setPassword(pw);
            QStringList entries = handler->listEntries();
            if (!entries.isEmpty()) {
                passwordCache[archivePath] = pw;
                loadArchiveEntries(entries, archivePath);
                return;
            }
        }
        bool ok;
        QString pw = QInputDialog::getText(this, "Password Required", QString("Enter password for %1").arg(QFileInfo(archivePath).fileName()), QLineEdit::Password, QString(), &ok);
        if (!ok) return;
        handler->setPassword(pw);
        QStringList entries = handler->listEntries();
        if (!entries.isEmpty()) {
            passwordCache[archivePath] = pw;
            if (!pw.isEmpty() && !globalPasswords.contains(pw)) globalPasswords << pw;
            loadArchiveEntries(entries, archivePath);
            return;
        }
        QMessageBox::warning(this, "Password Failed", "Password did not work.");
    }

    bool tryPasswordsForEntryAndExtract(const QString &entry, QString &outTmp) {
        QString apath = backend->archivePath();
        if (passwordCache.contains(apath)) {
            backend->setPassword(passwordCache[apath]);
            if (backend->extractEntryToTemp(entry, outTmp)) return true;
        }
        for (const QString &pw : globalPasswords) {
            backend->setPassword(pw);
            if (backend->extractEntryToTemp(entry, outTmp)) return true;
        }
        return false;
    }

    void promptPasswordForArchiveAndLoad(const QString &entryInCurrent) {
        bool ok;
        QString pw = QInputDialog::getText(this, "Password Required", QString("Enter password to extract %1").arg(entryInCurrent), QLineEdit::Password, QString(), &ok);
        if (!ok || pw.isEmpty()) return;
        backend->setPassword(pw);
        QString tmp;
        if (backend->extractEntryToTemp(entryInCurrent, tmp)) {
            passwordCache[backend->archivePath()] = pw;
            if (!globalPasswords.contains(pw)) globalPasswords << pw;
            CliArchiveHandler *nested = new CliArchiveHandler(this);
            if (nested->openArchive(tmp)) {
                archiveStack << QFileInfo(currentArchive).fileName() + ":" + entryInCurrent;
                updateStatusBar();
                delete backend;
                backend = nested;
                currentArchive = tmp;
                reloadArchive();
            }
        } else {
            QMessageBox::warning(this, "Extract Failed", "Could not extract nested archive with provided password.");
        }
    }

    void loadArchiveEntries(const QStringList &entries, const QString &archivePath) {
        archiveModel->clear();
        archiveModel->populateFromList(entries);
        auto meta = loadMetadata(backend);
        metadataView->setPlainText(QString("Version: %1\nCreated: %2\nTags: %3")
                                   .arg(meta.version).arg(meta.created).arg(meta.tags.join(", ")));
        archiveStack.clear();
        archiveStack << QFileInfo(archivePath).fileName();
        updateStatusBar();
        status->showMessage(QString("Opened: %1").arg(archivePath));
    }

    void reloadArchive() {
        archiveModel->clear();
        archiveModel->populateFromList(backend->listEntries());
        auto meta = loadMetadata(backend);
        metadataView->setPlainText(QString("Version: %1\nCreated: %2\nTags: %3")
                                   .arg(meta.version).arg(meta.created).arg(meta.tags.join(", ")));
        updateStatusBar();
    }

    void updateStatusBar() {
        QString s = archiveStack.join(" > ");
        QString lock = "";
        if (passwordCache.contains(backend->archivePath())) lock = " 🔒";
        status->showMessage(s + lock);
    }

    void previewFile(const QString &path) {
        QFileInfo fi(path);
        QMimeDatabase db;
        QMimeType mt = db.mimeTypeForFile(path);

        if (mt.inherits("text/plain")) {
            QFile f(path);
            if (f.open(QIODevice::ReadOnly)) {
                QTextStream ts(&f);
                QString content = ts.readAll();
                QDockWidget *dock = new QDockWidget(fi.fileName(), this);
                QTextEdit *te = new QTextEdit; te->setReadOnly(true); te->setPlainText(content);
                dock->setWidget(te);
                addDockWidget(Qt::BottomDockWidgetArea, dock);
            }
            return;
        }
        if (QImageReader(path).canRead()) {
            QDockWidget *dock = new QDockWidget(fi.fileName(), this);
            QLabel *lbl = new QLabel; lbl->setAlignment(Qt::AlignCenter);
            QPixmap pm(path);
            lbl->setPixmap(pm.scaled(400,400, Qt::KeepAspectRatio, Qt::SmoothTransformation));
            dock->setWidget(lbl);
            addDockWidget(Qt::BottomDockWidgetArea, dock);
            return;
        }
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    }

    QFileSystemModel *fsModel;
    QTreeView *fsView;
    ArchiveModel *archiveModel;
    ArchiveTreeView *archiveView;
    QSplitter *splitter;
    QDockWidget *metaDock;
    QTextEdit *metadataView;
    QStatusBar *status;

    ArchiveHandler *backend;
    QString currentArchive;

    QMap<QString, QString> passwordCache;
    QStringList globalPasswords;
    QStringList archiveStack;
};

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    MainWindow w;
    w.show();
    return app.exec();
}

#include "main.moc"
