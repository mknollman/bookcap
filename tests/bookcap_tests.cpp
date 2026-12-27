#include <QtTest>

#include "../src/util.h"

class BookcapTests : public QObject {
    Q_OBJECT

private slots:
    void parsesSlurpOutput();
    void parsesCompactSlurpOutput();
    void rejectsUnusableSelections();
    void picksTheWindowThatCoversTheArea();
    void ignoresOurOwnWindowAndHiddenOnes();
    void reportsNoWindowWhenNothingOverlaps();
    void parsesRmse();
    void checksAreaAgainstMonitorLayout();
    void recognisesTheEndCard();
    void recognisesOnlineReaderEndCards();
    void keepsRealProseContainingEndWords();
    void spotsADarkReaderPage();
    void leavesColourPagesAlone();
    void stripsVoxtypeProgressFromTranscripts();
    void keepsPlainTranscripts();
    void neverOverwritesAnExistingFile();
};

void BookcapTests::parsesSlurpOutput() {
    const auto area = bookcap::parseArea("100 200 300 400\n");
    QVERIFY(area.valid());
    QCOMPARE(area.x, 100);
    QCOMPARE(area.y, 200);
    QCOMPARE(area.w, 300);
    QCOMPARE(area.h, 400);
    QCOMPARE(area.grimGeometry(), QString("100,200 300x400"));
}

void BookcapTests::parsesCompactSlurpOutput() {
    const auto area = bookcap::parseArea("100,200 300x400");
    QVERIFY(area.valid());
    QCOMPARE(area.rect(), QRect(100, 200, 300, 400));

    // Monitors to the left of the primary have a negative origin.
    const auto negative = bookcap::parseArea("-1200 40 800 600");
    QVERIFY(negative.valid());
    QCOMPARE(negative.x, -1200);
}

void BookcapTests::rejectsUnusableSelections() {
    QVERIFY(!bookcap::parseArea("").valid());
    QVERIFY(!bookcap::parseArea("   ").valid());
    QVERIFY(!bookcap::parseArea("0 0 0 0").valid());
    QVERIFY(!bookcap::parseArea("nonsense").valid());
    QVERIFY(!bookcap::parseArea("10 10 300").valid());
}

void BookcapTests::picksTheWindowThatCoversTheArea() {
    const QByteArray clients = R"([
        {"address":"0x1","mapped":true,"hidden":false,"class":"firefox",
         "title":"Kindle Cloud Reader","at":[0,0],"size":[1920,1080]},
        {"address":"0x2","mapped":true,"hidden":false,"class":"foot",
         "title":"terminal","at":[0,900],"size":[800,400]}
    ])";

    const auto target = bookcap::findTargetWindow(clients, bookcap::parseArea("400 200 700 900"), "bookcap");
    QVERIFY(target.found);
    QCOMPARE(target.address, QString("0x1"));
    QCOMPARE(target.appClass, QString("firefox"));
}

void BookcapTests::ignoresOurOwnWindowAndHiddenOnes() {
    const QByteArray clients = R"([
        {"address":"0x1","mapped":true,"hidden":false,"class":"bookcap",
         "title":"bookcap","at":[0,0],"size":[1920,1080]},
        {"address":"0x2","mapped":true,"hidden":true,"class":"firefox",
         "title":"Kindle","at":[0,0],"size":[1920,1080]},
        {"address":"0x3","mapped":true,"hidden":false,"class":"brave-browser",
         "title":"Kindle Cloud Reader","at":[200,100],"size":[900,900]}
    ])";

    const auto target = bookcap::findTargetWindow(clients, bookcap::parseArea("400 200 700 700"), "bookcap");
    QVERIFY(target.found);
    QCOMPARE(target.address, QString("0x3"));
}

void BookcapTests::reportsNoWindowWhenNothingOverlaps() {
    const QByteArray clients = R"([
        {"address":"0x1","mapped":true,"hidden":false,"class":"firefox",
         "title":"Kindle","at":[0,0],"size":[500,500]}
    ])";
    const auto target = bookcap::findTargetWindow(clients, bookcap::parseArea("900 900 100 100"), "bookcap");
    QVERIFY(!target.found);
}

void BookcapTests::parsesRmse() {
    QCOMPARE(bookcap::parseRmse("0 (0)"), 0.0);
    QCOMPARE(bookcap::parseRmse("123.5 (0.0188)"), 0.0188);
    QCOMPARE(bookcap::parseRmse("0.25"), 0.25);
    // Unreadable output must look like a difference, never like a match.
    QCOMPARE(bookcap::parseRmse("compare: unable to open image"), 1.0);
}

void BookcapTests::checksAreaAgainstMonitorLayout() {
    // One 1920x1080 monitor at scale 1, as on a single-screen setup.
    const QByteArray single = R"([
        {"name":"eDP-1","x":0,"y":0,"width":1920,"height":1080,"scale":1.0,"transform":0}
    ])";
    QVERIFY(bookcap::areaOnScreen(bookcap::parseArea("100 100 800 900"), single));
    // A selection remembered from a multi-monitor desk (e.g. x=3702) is off
    // screen once only the laptop panel is connected.
    QVERIFY(!bookcap::areaOnScreen(bookcap::parseArea("3702 960 880 1620"), single));
    // Mostly off screen is not usable either.
    QVERIFY(!bookcap::areaOnScreen(bookcap::parseArea("1500 900 800 500"), single));
    QVERIFY(!bookcap::areaOnScreen(bookcap::parseArea("eDP-1"), single));

    // Scaled and rotated monitors: logical size is mode / scale, and an odd
    // transform swaps width and height.
    const QByteArray scaled = R"([
        {"name":"eDP-1","x":0,"y":0,"width":1920,"height":1200,"scale":1.5,"transform":0},
        {"name":"DP-8","x":1280,"y":0,"width":1920,"height":1080,"scale":1.0,"transform":3}
    ])";
    QVERIFY(bookcap::areaOnScreen(bookcap::parseArea("0 0 1280 800"), scaled));
    QVERIFY(bookcap::areaOnScreen(bookcap::parseArea("1280 0 1080 1920"), scaled));
    QVERIFY(!bookcap::areaOnScreen(bookcap::parseArea("1280 0 1920 1080"), scaled));
    QVERIFY(!bookcap::areaOnScreen(bookcap::parseArea("0 0 800 800"), QByteArray("[]")));
}

void BookcapTests::recognisesTheEndCard() {
    QVERIFY(bookcap::looksLikeEndOfBook("You've reached the end of this book.\nBack to top"));
    QVERIFY(bookcap::looksLikeEndOfBook("You\u2019ve reached the end of your sample"));
    QVERIFY(bookcap::looksLikeEndOfBook("Before you go"));
}

void BookcapTests::recognisesOnlineReaderEndCards() {
    QVERIFY(bookcap::looksLikeEndOfBook("This is the end of the preview."));
    QVERIFY(bookcap::looksLikeEndOfBook("You've reached the end of the sample"));
    QVERIFY(bookcap::looksLikeEndOfBook("You have reached the end of the preview.\nBuy the book to keep reading."));
    QVERIFY(bookcap::looksLikeEndOfBook("End of preview"));
    QVERIFY(bookcap::looksLikeEndOfBook("End of sample"));
}

void BookcapTests::keepsRealProseContainingEndWords() {
    QString prose;
    for (int i = 0; i < 120; ++i)
        prose += "The guide says you have reached the end of this chapter, then continues. ";
    QVERIFY(!bookcap::looksLikeEndOfBook(prose));
    QVERIFY(!bookcap::looksLikeEndOfBook("The quick brown fox jumps over the lazy dog."));
}

void BookcapTests::spotsADarkReaderPage() {
    // Kindle's dark theme: a near-black page with a few light glyph marks.
    QImage page(120, 160, QImage::Format_RGB32);
    page.fill(Qt::black);
    for (int row = 8; row < 150; row += 10)
        for (int x = 8; x < 100; x += 6)
            page.setPixel(x, row, QColor(235, 235, 235).rgb());
    QVERIFY(bookcap::looksLikeDarkPage(page));

    // The same page after inversion must not be inverted twice.
    QImage inverted = page.copy();
    inverted.invertPixels();
    QVERIFY(!bookcap::looksLikeDarkPage(inverted));
}

void BookcapTests::leavesColourPagesAlone() {
    QImage cover(120, 160, QImage::Format_RGB32);
    for (int y = 0; y < cover.height(); ++y) {
        for (int x = 0; x < cover.width(); ++x)
            cover.setPixel(x, y, QColor(220, 120, 40).rgb());
    }
    QVERIFY(!bookcap::looksLikeDarkPage(cover));
}

void BookcapTests::stripsVoxtypeProgressFromTranscripts() {
    const QString output = QStringLiteral(
        "Loading audio file: \"/tmp/chunk-000.wav\"\n"
        "Audio format: 16000 Hz, 1 channel(s), Int\n"
        "Processing 224000 samples (14.00s)...\n\n"
        "VAD backend: Energy VAD: 10.94s speech (78.1% of audio)\n"
        "VAD: 10.88s speech (77.7% of audio)\n\n"
        "And so my fellow Americans, ask not what your country can do for you.\n");
    QCOMPARE(bookcap::cleanTranscriptionOutput(output),
             QStringLiteral("And so my fellow Americans, ask not what your country can do for you."));
}

void BookcapTests::keepsPlainTranscripts() {
    QCOMPARE(bookcap::cleanTranscriptionOutput(QStringLiteral("  Hello there.\n\nSecond line.\n")),
             QStringLiteral("Hello there. Second line."));
    QVERIFY(bookcap::cleanTranscriptionOutput(QStringLiteral("\n\n")).isEmpty());
}

void BookcapTests::neverOverwritesAnExistingFile() {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString first = directory.filePath("book.pdf");
    QFile file(first);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.close();

    const QString second = bookcap::uniqueFilePath(first);
    QCOMPARE(second, directory.filePath("book-2.pdf"));

    QFile secondFile(second);
    QVERIFY(secondFile.open(QIODevice::WriteOnly));
    secondFile.close();
    QCOMPARE(bookcap::uniqueFilePath(first), directory.filePath("book-3.pdf"));
}

QTEST_GUILESS_MAIN(BookcapTests)
#include "bookcap_tests.moc"
