/// Electronic books: archives, formats, conversions and hostile files.
#include "books/BookFiles.h"
#include "core/Zip.h"
#include "TestSupport.h"

#include <QGuiApplication>
#include <QXmlStreamReader>

using namespace ::testing;
using namespace mse;
using namespace mse::testing_support;

namespace {

Book sample()
{
    Book book;
    book.title = QStringLiteral("L'été & <l'hiver>");
    book.authors = {QStringLiteral("Zoé Martin")};
    book.language = QStringLiteral("fr");
    // A PNG of one pixel.
    book.images[QStringLiteral("cover.png")] = QByteArray::fromBase64("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==");
    book.cover = QStringLiteral("cover.png");
    book.chapters = {{QStringLiteral("Un"), QStringLiteral("<h1>Un</h1><p>Première <b>page</b> 日本.</p>")},
                     {QStringLiteral("Deux"), QStringLiteral("<h1>Deux</h1><p>Seconde page.</p>")}};
    return book;
}

QString textOf(const Book& book)
{
    QString text;
    for (const auto& chapter : book.chapters) {
        text += bookText(chapter.html) + u' ';
    }
    return text.simplified();
}

} // namespace

// ---- Archives -----------------------------------------------------------------------------------------------

TEST(ZipTest, WritesWhatItReads)
{
    ZipWriter writer;
    writer.add(QStringLiteral("mimetype"), "x", false);
    writer.add(QStringLiteral("dossier/été.txt"), QByteArray(100000, 'a'));
    writer.add(QStringLiteral("empty"), {});
    const QByteArray data = writer.finish();
    EXPECT_LT(data.size(), 2000);
    const auto zip = ZipReader::open(data);
    ASSERT_TRUE(zip) << errorOf(zip);
    EXPECT_EQ(zip->names(), (QStringList{QStringLiteral("mimetype"), QStringLiteral("dossier/été.txt"), QStringLiteral("empty")}));
    EXPECT_EQ(zip->read(QStringLiteral("dossier/été.txt")).value_or(QByteArray()), QByteArray(100000, 'a'));
    EXPECT_EQ(zip->read(QStringLiteral("empty")).value_or("no"), QByteArray());
    EXPECT_FALSE(zip->read(QStringLiteral("none")));
    EXPECT_FALSE(zip->read(QStringLiteral("dossier/été.txt"), 1000)); // A small archive with a huge file.
}

TEST(ZipTest, ADamagedArchiveNeverCrashes)
{
    ZipWriter writer;
    writer.add(QStringLiteral("a"), "some text, some text, some text");
    writer.add(QStringLiteral("b"), "x", false);
    const QByteArray data = writer.finish();
    for (qsizetype size = 0; size < data.size(); ++size) {
        static_cast<void>(ZipReader::open(data.left(size)));
    }
    for (qsizetype at = 0; at < data.size(); ++at) {
        for (const char value : {'\0', '\x7f', '\xff'}) {
            QByteArray changed = data;
            changed[at] = value;
            if (const auto zip = ZipReader::open(changed)) {
                for (const auto& name : zip->names()) {
                    static_cast<void>(zip->read(name, 1 << 20));
                }
            }
        }
    }
}

// ---- HTML ---------------------------------------------------------------------------------------------------

struct HtmlCase
{
    const char* name;
    const char* html;
    const char* forbidden;
};
class HostileHtml : public TestWithParam<HtmlCase>
{
};
TEST_P(HostileHtml, IsCleaned)
{
    const QString clean = cleanHtml(QString::fromUtf8(GetParam().html));
    EXPECT_FALSE(clean.contains(QLatin1String(GetParam().forbidden), Qt::CaseInsensitive)) << clean.toStdString();
    EXPECT_TRUE(clean.contains(QStringLiteral("text"))) << clean.toStdString();
}
INSTANTIATE_TEST_SUITE_P(Attacks, HostileHtml,
                         Values(HtmlCase{"Script", "<p>text</p><script>alert(1)</script>", "alert"}, HtmlCase{"Event", "<p onclick='x()'>text</p>", "onclick"},
                                HtmlCase{"Style", "<style>p{background:url(http://a)}</style><p style='x'>text</p>", "style"},
                                HtmlCase{"Remote", "<img src='http://tracker.org/x.png'><p>text</p>", "tracker"}, HtmlCase{"Local", "<img src='file:///etc/passwd'>text", "passwd"},
                                HtmlCase{"Frame", "<iframe src='http://a.org'></iframe>text", "iframe"}, HtmlCase{"Form", "<form action='http://a.org'><input></form>text", "a.org"},
                                HtmlCase{"Javascript", "<a href='javascript:alert(1)'>text</a>", "javascript"}, HtmlCase{"Unclosed", "<p>text<script>alert(1)", "alert"},
                                HtmlCase{"Object", "text<object data='x'><embed src='y'></object>", "embed"}),
                         caseName<HtmlCase>);

TEST(CleanHtmlTest, TheOutputIsWellFormed)
{
    for (const char* html : {"<p>a<b>b</p>c</b>", "<ul><li>a<li>b</ul>", "a & b < c", "<br><hr>", "<p title=\"a&quot;b\">x</p>", "</div></p>x", "<<p>>"}) {
        QXmlStreamReader reader(QStringLiteral("<x>") + cleanHtml(QString::fromUtf8(html)) + QStringLiteral("</x>"));
        while (!reader.atEnd()) {
            reader.readNext();
        }
        EXPECT_FALSE(reader.hasError()) << html << " -> " << cleanHtml(QString::fromUtf8(html)).toStdString();
    }
}

// ---- Formats ------------------------------------------------------------------------------------------------

class BookFormat : public TestWithParam<const char*>
{
};
TEST_P(BookFormat, KeepsTheText)
{
    const QString format = QString::fromUtf8(GetParam());
    const auto data = writeBook(sample(), format);
    ASSERT_TRUE(data) << errorOf(data);
    const auto book = readBook(*data, format, QStringLiteral("name"));
    ASSERT_TRUE(book) << errorOf(book);
    const QString text = textOf(*book);
    for (const char* words : {"Première page 日本.", "Seconde page."}) {
        EXPECT_TRUE(text.contains(QString::fromUtf8(words))) << text.toStdString();
    }
    if (format != QLatin1String("txt")) {
        EXPECT_EQ(book->title, sample().title);
    }
    EXPECT_EQ(*writeBook(sample(), format), *data); // The same book gives the same file.
}
INSTANTIATE_TEST_SUITE_P(Formats, BookFormat, Values("epub", "mobi", "html", "txt"),
                         [](const auto& item) { return std::string(item.param); });

TEST(BookTest, AnEpubKeepsTheAuthorsTheChaptersAndTheCover)
{
    const auto book = readBook(*writeBook(sample(), QStringLiteral("epub")), QStringLiteral("epub"));
    ASSERT_TRUE(book) << errorOf(book);
    EXPECT_EQ(book->authors, sample().authors);
    EXPECT_EQ(book->language, QStringLiteral("fr"));
    EXPECT_GE(book->chapters.size(), 2);
    ASSERT_FALSE(book->cover.isEmpty());
    EXPECT_EQ(book->images.value(book->cover), sample().images.value(QStringLiteral("cover.png")));
}

TEST(BookTest, ReadsAFictionBook)
{
    const QByteArray data = "<?xml version='1.0'?><FictionBook xmlns='http://www.gribuser.ru/xml/fictionbook/2.0' xmlns:l='http://www.w3.org/1999/xlink'><description><title-info>"
                            "<author><first-name>Zoe</first-name><last-name>Martin</last-name></author><book-title>A title</book-title><lang>en</lang></title-info></description>"
                            "<body><section><title><p>One</p></title><p>Some <strong>text</strong>.</p><image l:href='#p'/></section></body>"
                            "<binary id='p' content-type='image/png'>iVBORw0KGgo=</binary></FictionBook>";
    const auto book = readBook(data, QStringLiteral("fb2"));
    ASSERT_TRUE(book) << errorOf(book);
    EXPECT_EQ(book->title, QStringLiteral("A title"));
    EXPECT_EQ(book->authors, QStringList{QStringLiteral("Zoe Martin")});
    EXPECT_TRUE(textOf(*book).contains(QStringLiteral("Some text.")));
    EXPECT_EQ(book->images.size(), 1);
    ZipWriter zip;
    zip.add(QStringLiteral("a.fb2"), data);
    EXPECT_TRUE(readBook(zip.finish(), QStringLiteral("fb2.zip")));
    for (qsizetype size = 0; size < data.size(); size += 7) {
        static_cast<void>(readBook(data.left(size), QStringLiteral("fb2")));
    }
    EXPECT_EQ(writeBook(*book, QStringLiteral("fb2")).error().code, ErrorCode::InvalidArgument);
}

TEST(BookTest, AProtectedEpubIsRefused)
{
    const auto data = writeBook(sample(), QStringLiteral("epub"));
    const auto zip = ZipReader::open(*data);
    ZipWriter writer;
    for (const auto& name : zip->names()) {
        writer.add(name, *zip->read(name), name != QLatin1String("mimetype"));
    }
    writer.add(QStringLiteral("META-INF/encryption.xml"),
               "<encryption xmlns='urn:oasis:names:tc:opendocument:xmlns:container'><EncryptedData xmlns='http://www.w3.org/2001/04/xmlenc#'>"
               "<EncryptionMethod Algorithm='http://www.w3.org/2001/04/xmlenc#aes128-cbc'/><CipherData><CipherReference URI='OEBPS/c1.xhtml'/></CipherData></EncryptedData></encryption>");
    const auto book = readBook(writer.finish(), QStringLiteral("epub"));
    ASSERT_FALSE(book);
    EXPECT_EQ(book.error().code, ErrorCode::Blocked);
}

TEST(BookTest, AProtectedMobiIsRefused)
{
    QByteArray data = *writeBook(sample(), QStringLiteral("mobi"));
    const auto record = qFromBigEndian<quint32>(data.constData() + 78);
    data[qsizetype(record) + 13] = '\x02'; // Encryption type of the PalmDOC header.
    const auto book = readBook(data, QStringLiteral("mobi"));
    ASSERT_FALSE(book);
    EXPECT_EQ(book.error().code, ErrorCode::Blocked);
}

TEST(BookTest, ADamagedFileNeverCrashes)
{
    for (const char* format : {"epub", "mobi"}) {
        const QByteArray data = *writeBook(sample(), QString::fromUtf8(format));
        const qsizetype step = std::max<qsizetype>(1, data.size() / 150);
        for (qsizetype at = 0; at < data.size(); at += step) {
            static_cast<void>(readBook(data.left(at), QString::fromUtf8(format)));
            QByteArray changed = data;
            changed[at] = char(~changed[at]);
            static_cast<void>(readBook(changed, QString::fromUtf8(format)));
        }
    }
}

struct NameCase
{
    const char* name;
    const char* path;
    const char* format;
};
class BookName : public TestWithParam<NameCase>
{
};
TEST_P(BookName, GivesTheFormat)
{
    EXPECT_EQ(bookFormat(QString::fromUtf8(GetParam().path)), QString::fromUtf8(GetParam().format));
}
INSTANTIATE_TEST_SUITE_P(Names, BookName,
                         Values(NameCase{"Epub", "/a/B.EPUB", "epub"}, NameCase{"Azw", "a.azw3", "azw3"}, NameCase{"Pdf", "a.pdf", "pdf"},
                                NameCase{"Zip", "a.fb2.zip", "fb2.zip"}, NameCase{"Other", "a.exe", ""}, NameCase{"None", "epub", ""}),
                         caseName<NameCase>);

// ---- Files --------------------------------------------------------------------------------------------------

class ConversionTest : public DirectoryTest
{
};

TEST_F(ConversionTest, GoesThroughEveryFormat)
{
    ASSERT_TRUE(saveBook(sample(), at(QStringLiteral("a.epub"))));
    QString previous = at(QStringLiteral("a.epub"));
    for (const char* format : {"mobi", "html", "epub", "txt"}) {
        const QString next = at(QStringLiteral("b.") + QString::fromUtf8(format));
        const auto converted = convertBook(previous, next);
        ASSERT_TRUE(converted) << format << ' ' << converted.error().message.toStdString();
        previous = next;
    }
    EXPECT_TRUE(QString::fromUtf8(*readFile(previous)).contains(QStringLiteral("Seconde page.")));
}

TEST_F(ConversionTest, APdfCanBeWrittenAndRead)
{
    const QString path = at(QStringLiteral("a.pdf"));
    ASSERT_TRUE(saveBook(sample(), path));
    EXPECT_TRUE(readFile(path)->startsWith("%PDF-"));
    if (!canReadPdf()) {
        GTEST_SKIP() << "Compiled without Qt PDF";
    }
    const auto book = loadBook(path);
    ASSERT_TRUE(book) << errorOf(book);
    EXPECT_TRUE(textOf(*book).contains(QStringLiteral("Seconde page"))) << textOf(*book).toStdString();
}

TEST_F(ConversionTest, NeverReplacesAFile)
{
    ASSERT_TRUE(saveBook(sample(), at(QStringLiteral("a.epub"))));
    ASSERT_TRUE(writeFile(at(QStringLiteral("b.txt")), "mine"));
    EXPECT_FALSE(convertBook(at(QStringLiteral("a.epub")), at(QStringLiteral("b.txt"))));
    EXPECT_EQ(*readFile(at(QStringLiteral("b.txt"))), "mine");
    EXPECT_FALSE(convertBook(at(QStringLiteral("a.epub")), at(QStringLiteral("b.exe"))));
    EXPECT_FALSE(convertBook(at(QStringLiteral("none.epub")), at(QStringLiteral("c.txt"))));
}

int main(int argc, char* argv[])
{
    QGuiApplication application(argc, argv); // The writer of PDF files needs the fonts.
    InitGoogleMock(&argc, argv);
    return RUN_ALL_TESTS();
}
