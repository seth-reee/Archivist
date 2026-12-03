#define main archivist_application_main
#include "main.cpp"
#undef main

#include <QCoreApplication>
#include <QDebug>
#include <cstdio>
#include <cstdlib>

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QString error;
    auto require = [&](bool condition, const char *message) {
        if (!condition) {
            std::fprintf(stderr, "%s: %s\n", message, qPrintable(error));
            std::fflush(stderr);
            std::abort();
        }
    };
    QTemporaryDir temp;
    require(temp.isValid(), "temporary directory");
    const QString folder = temp.path() + "/Project";
    require(QDir().mkpath(folder + "/nested/empty"), "input directories");
    auto write = [&](const QString &path, const QByteArray &bytes) {
        QFile file(path);
        require(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size(), "write fixture");
    };
    write(folder + "/nested/note.txt", "hello");
    write(folder + "/.hidden", "hidden");
    const QString loose = temp.path() + "/loose.txt";
    write(loose, "loose");
    require(QFile::link(loose, folder + "/link"), "symlink fixture");
    QMimeData dropped;
    dropped.setUrls({QUrl::fromLocalFile(loose), QUrl::fromLocalFile(folder), QUrl::fromLocalFile(loose)});
    require(localDropPaths(&dropped) == QStringList({loose, folder}), "accept local file and directory drops and deduplicate");
    dropped.setUrls({QUrl::fromLocalFile(loose), QUrl("https://example.com/file")});
    require(localDropPaths(&dropped).isEmpty(), "reject mixed remote drops");
    dropped.setUrls({QUrl::fromLocalFile(temp.path() + "/missing")});
    require(localDropPaths(&dropped).isEmpty(), "reject missing files");
    QWidget dropTarget;
    QStringList received;
    new FileDropFilter(&dropTarget, [&](const QStringList &paths) { received = paths; });
    dropped.setUrls({QUrl::fromLocalFile(loose)});
    QDragEnterEvent enter(QPoint(5, 5), Qt::CopyAction, &dropped, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&dropTarget, &enter);
    require(enter.isAccepted(), "widget accepts incoming file drag");
    QDropEvent drop(QPointF(5, 5), Qt::CopyAction | Qt::MoveAction, &dropped, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&dropTarget, &drop);
    require(drop.isAccepted() && drop.dropAction() == Qt::CopyAction, "file drop accepts copy only");
    QApplication::processEvents();
    require(received == QStringList({loose}), "file drop dispatches paths after native event");
    applyOmarchyPalette(app);
    MainWindow window;
    auto *table = window.findChild<QTableView *>();
    require(table && table->viewport()->acceptDrops(), "archive table accepts external drops");
    QDragEnterEvent tableEnter(QPoint(5, 5), Qt::CopyAction, &dropped, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(table->viewport(), &tableEnter);
    require(tableEnter.isAccepted(), "archive table accepts file drag through viewport");
    // Many-entry archives exercise model installation and worker/UI separation.
    const QString large = temp.path() + "/many.tar";
    archive *many = archive_write_new();
    archive_write_set_format_pax_restricted(many);
    require(archive_write_open_filename(many, QFile::encodeName(large).constData()) == ARCHIVE_OK,
            "open many-entry fixture");
    for (int i = 0; i < 30000; ++i) {
        archive_entry *item = archive_entry_new();
        const QByteArray name = QString("file-%1.txt").arg(i, 5, 10, QChar('0')).toUtf8();
        archive_entry_set_pathname(item, name.constData());
        archive_entry_set_filetype(item, AE_IFREG);
        archive_entry_set_perm(item, 0644);
        archive_entry_set_size(item, 0);
        require(archive_write_header(many, item) == ARCHIVE_OK, "write many-entry header");
        archive_entry_free(item);
    }
    archive_write_close(many);
    archive_write_free(many);
    bool uiResponsive = false;
    QTimer::singleShot(0, &window, [&] {
        uiResponsive = true;
        auto *popup = window.findChild<QDialog *>();
        require(popup && popup->isVisible() && popup->windowTitle().contains("many.tar"),
                "scanning popup appears immediately with archive name");
        auto *bar = popup->findChild<QProgressBar *>();
        require(bar && bar->maximum() == 1000, "scan displays byte progress");
        bool hasDetails = false;
        for (auto *label : popup->findChildren<QLabel *>())
            hasDetails |= label->text().contains("entries found") && label->text().contains("elapsed");
        require(hasDetails, "scan displays entry count and elapsed time");
    });
    window.openArchive(large);
    require(uiResponsive && table->model()->rowCount() == 30000,
            "large archive opens while UI events are serviced");
    int checks = 0;
    QList<Entry> canceledEntries;
    require(!listArchive(large, &canceledEntries, &error, [&] { return ++checks < 10; }) &&
            error == "Canceled" && canceledEntries.size() == 9, "cancel archive scan");
    error.clear();
    window.show();
    QApplication::processEvents();
    table->clearSelection();
    auto mouse = [&](QEvent::Type type, const QPoint &point, Qt::MouseButton button,
                     Qt::MouseButtons buttons, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        QMouseEvent event(type, QPointF(point), QPointF(table->viewport()->mapToGlobal(point)),
                          button, buttons, modifiers);
        QApplication::sendEvent(table->viewport(), &event);
    };
    const QPoint first = table->visualRect(table->model()->index(0, 0)).center();
    const QPoint fifth = table->visualRect(table->model()->index(4, 0)).center();
    mouse(QEvent::MouseButtonPress, first, Qt::LeftButton, Qt::LeftButton);
    require(!table->dragEnabled(), "fresh row gesture selects instead of exporting");
    mouse(QEvent::MouseMove, fifth, Qt::NoButton, Qt::LeftButton);
    mouse(QEvent::MouseButtonRelease, fifth, Qt::LeftButton, Qt::NoButton);
    require(table->selectionModel()->selectedRows().size() == 5, "drag selects row range");
    QApplication::processEvents();
    const QImage painted = table->viewport()->grab().toImage();
    const QRect selectedRect = table->visualRect(table->model()->index(0, 1));
    const QRect plainRect = table->visualRect(table->model()->index(6, 1));
    const QColor highlight = app.palette().color(QPalette::Highlight);
    auto highlightFraction = [&](const QRect &rect) {
        const QRect area = rect.adjusted(2, 2, -2, -2).intersected(painted.rect());
        require(!area.isEmpty(), "highlight sample is inside the visible viewport");
        int matching = 0;
        for (int y = area.top(); y <= area.bottom(); ++y)
            for (int x = area.left(); x <= area.right(); ++x)
                matching += painted.pixelColor(x, y) == highlight;
        return double(matching) / (area.width() * area.height());
    };
    // Font metrics and missing-font glyphs can put text at any single sample point.
    require(highlightFraction(selectedRect) > 0.5 && highlightFraction(plainRect) < 0.1,
            "selected rows visibly render the theme accent background");
    mouse(QEvent::MouseButtonPress, first, Qt::LeftButton, Qt::LeftButton);
    require(table->dragEnabled(), "normal drag exports an existing selection");
    require(table->selectionModel()->selectedRows().size() == 5, "export press preserves selected range");
    mouse(QEvent::MouseButtonRelease, first, Qt::LeftButton, Qt::NoButton);
    mouse(QEvent::MouseButtonPress, first, Qt::LeftButton, Qt::LeftButton, Qt::AltModifier);
    require(table->dragEnabled(), "Alt-drag enables export of existing selection");
    mouse(QEvent::MouseButtonRelease, first, Qt::LeftButton, Qt::NoButton, Qt::AltModifier);
    const QSet<QString> expected{"Project", "Project/nested", "Project/nested/empty",
        "Project/nested/note.txt", "Project/.hidden", "loose.txt"};
    for (auto format : {WriteFormat::Zip, WriteFormat::SevenZip, WriteFormat::Tar,
                        WriteFormat::Gzip, WriteFormat::Bzip2, WriteFormat::Xz, WriteFormat::Zstd}) {
        const QString path = temp.path() + "/test" + formatExtension(format);
        require(createArchive(path, format, 3, {folder + "/", loose}, &error), "create mixed archive");
        QList<Entry> entries;
        require(listArchive(path, &entries, &error), "list mixed archive");
        QSet<QString> names;
        for (const auto &entry : entries) names.insert(entry.path);
        require(names == expected, "preserve directory structure and skip symlinks");
        const QString dest = temp.path() + "/extract" + formatExtension(format);
        require(QDir().mkpath(dest), "extraction directory");
        int written = 0, skipped = 0;
        require(extractArchive(path, dest, {}, true, &written, &skipped, &error), "extract archive");
        QFile content(dest + "/Project/nested/note.txt");
        require(content.open(QIODevice::ReadOnly) && content.readAll() == "hello", "round trip file content");
        require(QFileInfo(dest + "/Project/nested/empty").isDir(), "round trip empty folder");
    }
    const Entry rootDir{"Project", 0, {}, true, false};
    const Entry nestedFile{"Project/note.txt", 5, {}, false, true};
    const Entry looseFile{"note.txt", 5, {}, false, true};
    require(hasSingleRootFolder({rootDir, nestedFile}), "recognize explicit root folder");
    require(hasSingleRootFolder({nestedFile}), "recognize implicit root folder");
    require(hasSingleRootFolder({rootDir}), "recognize single empty root folder");
    require(!hasSingleRootFolder({looseFile}), "single loose file needs wrapper");
    require(!hasSingleRootFolder({rootDir, nestedFile, looseFile}), "mixed root items need wrapper");
    require(!hasSingleRootFolder({nestedFile, {"Other/note.txt", 5, {}, false, true}}), "multiple root folders need wrapper");
    require(extractionFolderName("/tmp/Photos.TAR.GZ") == "Photos", "strip compound archive suffix");
    require(extractionFolderName("/tmp/Photos.2026.zip") == "Photos.2026", "preserve dots in archive name");
    const QString wrapped = createExtractionFolder(temp.path(), "/tmp/test.tar.gz", &error);
    require(wrapped == temp.path() + "/test" && QFileInfo(wrapped).isDir(), "create archive-named extraction folder");
    const QString collision = createExtractionFolder(temp.path(), "/tmp/test.zip", &error);
    require(collision == temp.path() + "/test (2)", "avoid merging into existing extraction folder");
    int wrapperWritten = 0, wrapperSkipped = 0;
    require(extractArchive(temp.path() + "/test.zip", wrapped, {}, true, &wrapperWritten, &wrapperSkipped, &error), "extract mixed archive into wrapper");
    require(QFileInfo(wrapped + "/loose.txt").isFile() && QFileInfo(wrapped + "/Project/nested/note.txt").isFile(), "wrapper contains all root items");
    const QString selectedOutput = temp.path() + "/drag-selection";
    require(QDir().mkpath(selectedOutput), "drag staging directory");
    int written = 0, skipped = 0;
    require(extractArchive(temp.path() + "/test.zip", selectedOutput, {"Project/nested"}, false,
                           &written, &skipped, &error), "stage selected folder for dragging");
    require(QFileInfo(selectedOutput + "/Project/nested/note.txt").isFile(), "drag selected folder includes descendants");
    require(QFileInfo(selectedOutput + "/Project/nested/empty").isDir(), "drag preserves empty folders");
    require(!QFileInfo::exists(selectedOutput + "/loose.txt") &&
            !QFileInfo::exists(selectedOutput + "/Project/.hidden"), "drag excludes unselected entries");
    const QString zip = folder + "/inside.zip";
    require(createArchive(zip, WriteFormat::Zip, 3, {folder}, &error), "archive inside selected folder");
    QList<Entry> entries;
    require(listArchive(zip, &entries, &error), "list inside archive");
    require(entries.size() == expected.size() - 1, "exclude archive output and temporary files");
    const QString second = temp.path() + "/Second";
    require(QDir().mkpath(second), "added directory");
    require(saveEdits(zip, {}, {}, {second}, &error), "add folder to existing archive");
    entries.clear();
    require(listArchive(zip, &entries, &error), "list edited archive");
    require(std::any_of(entries.cbegin(), entries.cend(), [](const Entry &e) { return e.path == "Second" && e.directory; }), "added empty directory exists");

    QList<ArchiveInput> inputs;
    require(collectInputs({folder}, zip, &inputs, &error, {}), "snapshot RAR inputs");
    const QString staging = folder + "/staging";
    QStringList names;
    require(stageRarFiles(inputs, staging, &names, &error, {}), "stage RAR directory inside input");
    require(QFileInfo(staging + "/Project/nested/empty").isDir(), "stage empty folder");
    require(!QFileInfo::exists(staging + "/Project/staging"), "no recursive staging");
    require(!QFileInfo::exists(staging + "/Project/inside.zip"), "exclude existing output archive");

    // Theme palette, contrast, fallback, and live icon-tinting tests.
    const QByteArray previousThemeDir = qgetenv("ARCHIVIST_THEME_DIR");
    auto restoreThemeEnv = [&] {
        if (previousThemeDir.isNull()) qunsetenv("ARCHIVIST_THEME_DIR");
        else qputenv("ARCHIVIST_THEME_DIR", previousThemeDir);
    };
    auto applyThemeToml = [&](const QString &slug, const QByteArray &toml) {
        const QString dir = temp.path() + "/theme-" + slug;
        require(QDir().mkpath(dir), "create test theme dir");
        write(dir + "/colors.toml", toml);
        qputenv("ARCHIVIST_THEME_DIR", dir.toUtf8());
        applyOmarchyPalette(app);
        QApplication::processEvents();
    };
    auto opaqueMeanLightness = [&](const QPixmap &pixmap) {
        const QImage img = pixmap.toImage().convertToFormat(QImage::Format_ARGB32);
        double sum = 0.0;
        int count = 0;
        for (int y = 0; y < img.height(); ++y) {
            for (int x = 0; x < img.width(); ++x) {
                const QColor c = img.pixelColor(x, y);
                if (c.alpha() > 128) {
                    sum += c.lightnessF();
                    ++count;
                }
            }
        }
        require(count > 0, "icon contains opaque pixels");
        return sum / count;
    };

    // 1. Windows 2000 theme (also exercises double/single/bare hex and trailing comments).
    applyThemeToml("win2k",
        "mode = \"light\"\n"
        "accent = \"#0a246a\" # classic navy\n"
        "selection = '#0a246a'\n"
        "selection_background = #0a246a # bare hex\n"
        "selection_foreground = \"#ffffff\"\n"
        "muted = \"#808080\"\n"
        "background = \"#ffffff\"\n"
        "dark_background = \"#d4d0c8\"\n"
        "darker_background = \"#808080\"\n"
        "lighter_background = \"#d4d0c8\"\n"
        "foreground = \"#000000\"\n"
        "dark_foreground = \"#808080\"\n"
        "light_foreground = \"#404040\"\n");
    {
        const QPalette pal = app.palette();
        require(pal.color(QPalette::Base) == QColor("#ffffff"), "win2k Base is white");
        require(pal.color(QPalette::Window) == QColor("#d4d0c8"), "win2k Window is classic gray");
        require(pal.color(QPalette::Button) == QColor("#d4d0c8"), "win2k Button is classic gray");
        require(pal.color(QPalette::WindowText) == QColor("#000000"), "win2k WindowText is black");
        require(pal.color(QPalette::Highlight) == QColor("#0a246a"), "win2k Highlight is navy");
        require(pal.color(QPalette::HighlightedText) == QColor("#ffffff"), "win2k HighlightedText is white");
        require(pal.color(QPalette::AlternateBase) != pal.color(QPalette::Base), "win2k AlternateBase has zebra stripe");
        require(pal.color(QPalette::Disabled, QPalette::ButtonText) == QColor("#808080"), "win2k disabled text keeps #808080");
        require(pal.color(QPalette::PlaceholderText) == QColor("#808080"), "win2k placeholder text is #808080");
        require(pal.color(QPalette::ToolTipBase) == QColor("#ffffff") &&
                pal.color(QPalette::ToolTipText) == QColor("#000000"), "win2k tooltip colors");
        auto *titleIcon = window.findChild<QLabel *>("archivistTitleIcon");
        require(titleIcon && !titleIcon->pixmap().isNull(), "header logo label has pixmap");
        require(opaqueMeanLightness(titleIcon->pixmap()) < 0.2, "win2k header icon is dark-tinted");
        const QPixmap hidpi = themedArchivistIcon(QColor("#ffffff"), 42, 2.0);
        require(!hidpi.isNull() && hidpi.devicePixelRatio() == 2.0 &&
                opaqueMeanLightness(hidpi) > 0.85, "themedArchivistIcon supports DPR and light tint");
    }

    // 2. Omarchy white theme (fixes invisible disabled buttons and black placeholder text).
    applyThemeToml("white",
        "mode = \"light\"\n"
        "accent = \"#6e6e6e\"\n"
        "selection = \"#c0c0c0\"\n"
        "muted = \"#808080\"\n"
        "background = \"#ffffff\"\n"
        "dark_background = \"#f5f5f5\"\n"
        "darker_background = \"#e8e8e8\"\n"
        "lighter_background = \"#c0c0c0\"\n"
        "foreground = \"#000000\"\n"
        "dark_foreground = \"#c0c0c0\"\n"
        "light_foreground = \"#000000\"\n");
    {
        const QPalette pal = app.palette();
        require(pal.color(QPalette::Base) == QColor("#ffffff"), "white Base is #ffffff");
        require(pal.color(QPalette::Window) == QColor("#f5f5f5"), "white Window is #f5f5f5");
        require(pal.color(QPalette::Button) == QColor("#f5f5f5"), "white Button is #f5f5f5");
        require(pal.color(QPalette::Highlight) == QColor("#c0c0c0"), "white Highlight is #c0c0c0");
        require(pal.color(QPalette::HighlightedText) == QColor("#000000"), "white HighlightedText is black");
        require(contrastRatio(pal.color(QPalette::Highlight), pal.color(QPalette::Base)) >= 1.35, "white selection is visible");
        require(contrastRatio(pal.color(QPalette::Disabled, QPalette::ButtonText), pal.color(QPalette::Button)) >= 2.5,
                "white disabled buttons are readable");
        require(pal.color(QPalette::PlaceholderText) != pal.color(QPalette::Text) &&
                contrastRatio(pal.color(QPalette::PlaceholderText), pal.color(QPalette::Base)) >= 2.5,
                "white placeholder text is distinct and readable");
    }

    // 3. Minimal light theme omitting all secondary keys.
    applyThemeToml("minimal-light",
        "background = \"#ffffff\"\n"
        "foreground = \"#000000\"\n");
    {
        const QPalette pal = app.palette();
        require(pal.color(QPalette::Base) == QColor("#ffffff"), "minimal light Base");
        require(pal.color(QPalette::Window).lightnessF() > 0.8 &&
                pal.color(QPalette::Window) != pal.color(QPalette::Base), "minimal light derives light Window");
        require(pal.color(QPalette::Button).lightnessF() > 0.8, "minimal light derives light Button");
        require(pal.color(QPalette::Highlight) != pal.color(QPalette::Base) &&
                contrastRatio(pal.color(QPalette::Highlight), pal.color(QPalette::Base)) >= 1.35,
                "minimal light derives visible Highlight");
        require(contrastRatio(pal.color(QPalette::HighlightedText), pal.color(QPalette::Highlight)) >= 4.5,
                "minimal light HighlightedText has WCAG AA contrast");
        require(contrastRatio(pal.color(QPalette::Disabled, QPalette::ButtonText), pal.color(QPalette::Window)) >= 2.5,
                "minimal light disabled text is readable");
        require(contrastRatio(pal.color(QPalette::PlaceholderText), pal.color(QPalette::Base)) >= 2.5,
                "minimal light placeholder text is readable");
        require(contrastRatio(pal.color(QPalette::Mid), pal.color(QPalette::Window)) >= 1.4,
                "minimal light border is visible");
    }

    // 4. Dark theme (matte-black) + live icon reload back to light tint.
    applyThemeToml("matte-black",
        "mode = \"dark\"\n"
        "accent = \"#e68e0d\"\n"
        "selection = \"#2a2a2a\"\n"
        "muted = \"#333333\"\n"
        "background = \"#121212\"\n"
        "dark_background = \"#0d0d0d\"\n"
        "darker_background = \"#090909\"\n"
        "lighter_background = \"#1e1e1e\"\n"
        "foreground = \"#bebebe\"\n"
        "dark_foreground = \"#555555\"\n"
        "light_foreground = \"#8a8a8d\"\n");
    {
        const QPalette pal = app.palette();
        require(pal.color(QPalette::Base) == QColor("#121212"), "matte-black Base");
        require(pal.color(QPalette::Window) == QColor("#0d0d0d"), "matte-black Window");
        require(pal.color(QPalette::Button) == QColor("#1e1e1e"), "matte-black Button");
        require(pal.color(QPalette::Highlight) == QColor("#e68e0d"), "matte-black falls back to accent for Highlight");
        require(contrastRatio(pal.color(QPalette::HighlightedText), pal.color(QPalette::Highlight)) >= 4.5,
                "matte-black HighlightedText contrast");
        auto *titleIcon = window.findChild<QLabel *>("archivistTitleIcon");
        require(titleIcon && opaqueMeanLightness(titleIcon->pixmap()) > 0.65,
                "live reload updates header icon to light tint on dark theme");
    }

    restoreThemeEnv();
    return 0;
}
