#define SPORA_UNIT_TESTS
#include "../src/main.cpp"

#include <cstring>
#include <exception>
#include <iostream>
#include <stdexcept>

namespace
{
int g_failedAssertions = 0;

void Expect(bool condition, const char* message)
{
    if (!condition)
    {
        ++g_failedAssertions;
        std::cerr << "FAILED: " << message << '\n';
    }
}

void ExpectEqual(const std::wstring& actual, const std::wstring& expected, const char* message)
{
    if (actual != expected)
    {
        ++g_failedAssertions;
        std::wcerr << L"FAILED: " << message << L"\n  expected: " << expected << L"\n  actual:   " << actual << L'\n';
    }
}

void ExpectEqual(uint32_t actual, uint32_t expected, const char* message)
{
    if (actual != expected)
    {
        ++g_failedAssertions;
        std::cerr << "FAILED: " << message << "\n  expected: " << expected << "\n  actual:   " << actual << '\n';
    }
}

uint16_t ReadUInt16(const std::vector<unsigned char>& bytes, size_t offset)
{
    if (offset + 1 >= bytes.size())
    {
        throw std::out_of_range("ReadUInt16");
    }

    return static_cast<uint16_t>(bytes[offset]) |
        static_cast<uint16_t>(static_cast<uint16_t>(bytes[offset + 1]) << 8);
}

uint32_t ReadUInt32(const std::vector<unsigned char>& bytes, size_t offset)
{
    return static_cast<uint32_t>(ReadUInt16(bytes, offset)) |
        (static_cast<uint32_t>(ReadUInt16(bytes, offset + 2)) << 16);
}

class BitReader
{
public:
    explicit BitReader(const std::vector<unsigned char>& bytes)
        : bytes_(bytes)
    {
    }

    uint16_t ReadBits(int bitCount)
    {
        uint16_t value = 0;
        for (int bit = 0; bit < bitCount; ++bit)
        {
            if (byteOffset_ >= bytes_.size())
            {
                throw std::runtime_error("Unexpected end of deflate stream");
            }

            value = static_cast<uint16_t>(value | (((bytes_[byteOffset_] >> bitOffset_) & 1) << bit));
            ++bitOffset_;
            if (bitOffset_ == kBitsPerByte)
            {
                bitOffset_ = 0;
                ++byteOffset_;
            }
        }

        return value;
    }

private:
    const std::vector<unsigned char>& bytes_;
    size_t byteOffset_ = 0;
    int bitOffset_ = 0;
};

int DecodeFixedHuffmanSymbol(BitReader& reader)
{
    uint16_t code = 0;
    for (int bitCount = 1; bitCount <= 9; ++bitCount)
    {
        code = static_cast<uint16_t>(code | (reader.ReadBits(1) << (bitCount - 1)));
        const uint16_t canonicalCode = ReverseBits(code, bitCount);

        if (bitCount == 7 && canonicalCode <= 23)
        {
            return 256 + canonicalCode;
        }

        if (bitCount == 8)
        {
            if (canonicalCode >= 0x30 && canonicalCode <= 0xBF)
            {
                return canonicalCode - 0x30;
            }

            if (canonicalCode >= 0xC0 && canonicalCode <= 0xC7)
            {
                return 280 + (canonicalCode - 0xC0);
            }
        }

        if (bitCount == 9 && canonicalCode >= 0x190 && canonicalCode <= 0x1FF)
        {
            return 144 + (canonicalCode - 0x190);
        }
    }

    throw std::runtime_error("Invalid fixed Huffman symbol");
}

int DecodeDeflateLength(BitReader& reader, int symbol)
{
    static constexpr int kLengthBases[] = {
        3, 4, 5, 6, 7, 8, 9, 10,
        11, 13, 15, 17, 19, 23, 27, 31,
        35, 43, 51, 59, 67, 83, 99, 115,
        131, 163, 195, 227, 258};
    static constexpr int kLengthExtraBits[] = {
        0, 0, 0, 0, 0, 0, 0, 0,
        1, 1, 1, 1, 2, 2, 2, 2,
        3, 3, 3, 3, 4, 4, 4, 4,
        5, 5, 5, 5, 0};

    const int index = symbol - 257;
    return kLengthBases[index] + reader.ReadBits(kLengthExtraBits[index]);
}

int DecodeDeflateDistance(BitReader& reader)
{
    static constexpr int kDistanceBases[] = {
        1, 2, 3, 4, 5, 7, 9, 13,
        17, 25, 33, 49, 65, 97, 129, 193,
        257, 385, 513, 769, 1025, 1537, 2049, 3073,
        4097, 6145, 8193, 12289, 16385, 24577};
    static constexpr int kDistanceExtraBits[] = {
        0, 0, 0, 0, 1, 1, 2, 2,
        3, 3, 4, 4, 5, 5, 6, 6,
        7, 7, 8, 8, 9, 9, 10, 10,
        11, 11, 12, 12, 13, 13};

    const int symbol = ReverseBits(reader.ReadBits(5), 5);
    return kDistanceBases[symbol] + reader.ReadBits(kDistanceExtraBits[symbol]);
}

std::vector<unsigned char> InflateSingleFixedHuffmanBlock(const std::vector<unsigned char>& compressed)
{
    BitReader reader(compressed);
    Expect(reader.ReadBits(1) == kDeflateFinalBlock, "deflate block should be final");
    Expect(reader.ReadBits(2) == kDeflateFixedHuffmanBlock, "deflate block should use fixed Huffman codes");

    std::vector<unsigned char> output;
    for (;;)
    {
        const int symbol = DecodeFixedHuffmanSymbol(reader);
        if (symbol < 256)
        {
            output.push_back(static_cast<unsigned char>(symbol));
        }
        else if (symbol == kDeflateEndOfBlockSymbol)
        {
            return output;
        }
        else
        {
            const int length = DecodeDeflateLength(reader, symbol);
            const int distance = DecodeDeflateDistance(reader);
            const size_t copyStart = output.size() - static_cast<size_t>(distance);

            for (int index = 0; index < length; ++index)
            {
                output.push_back(output[copyStart + static_cast<size_t>(index)]);
            }
        }
    }
}

std::vector<unsigned char> Bytes(std::string text)
{
    return std::vector<unsigned char>(text.begin(), text.end());
}

void TestPathHelpers()
{
    ExpectEqual(GetFileNameFromPath(L"C:\\logs\\ApiGateway_100626.log"), L"ApiGateway_100626.log", "GetFileNameFromPath handles backslashes");
    ExpectEqual(GetFileNameFromPath(L"/var/log/plain.txt"), L"plain.txt", "GetFileNameFromPath handles slashes");
    ExpectEqual(GetFileExtension(L"Service.LOG"), L".log", "GetFileExtension normalizes case");
    ExpectEqual(GetLogGroupName(L"C:\\logs\\PaymentService_100626.log"), L"PaymentService", "GetLogGroupName strips date suffix");
    ExpectEqual(GetLogGroupName(L"C:\\logs\\Payment_Service.log"), L"Payment_Service", "GetLogGroupName leaves non-date suffix");
    ExpectEqual(EnsureZipExtension(L"C:\\logs\\bundle"), L"C:\\logs\\bundle.zip", "EnsureZipExtension appends missing extension");
    ExpectEqual(EnsureZipExtension(L"C:\\logs\\bundle.ZIP"), L"C:\\logs\\bundle.ZIP", "EnsureZipExtension preserves existing zip extension");
}

void TestCrc32()
{
    ExpectEqual(CalculateCrc32({}), 0u, "CRC32 of empty input");
    ExpectEqual(CalculateCrc32(Bytes("123456789")), 0xCBF43926u, "CRC32 standard check value");
}

void TestSearchMatches()
{
    const std::wstring text =
        L"[INF] request complete id=ABC-123\n"
        L"[ERR] payment failed id=XYZ-987\r\n"
        L"[DBG] retry scheduled";

    std::wstring errorMessage;
    std::vector<SearchMatch> matches = FindSearchMatches(text, L"PAYMENT", false, &errorMessage);
    Expect(errorMessage.empty(), "literal search should not report an error");
    Expect(matches.size() == 1, "literal search is case-insensitive");
    Expect(matches[0].lineNumber == 2, "literal search reports the matching line number");
    Expect(matches[0].lineText == L"[ERR] payment failed id=XYZ-987", "literal search trims carriage returns from result text");
    Expect(matches[0].length == 7, "literal search reports query length");

    matches = FindSearchMatches(text, L"id=[A-Z]+-[0-9]+", true, &errorMessage);
    Expect(errorMessage.empty(), "regex search should not report an error for valid patterns");
    Expect(matches.size() == 2, "regex search finds matching lines");
    Expect(matches[0].lineNumber == 1, "regex search reports first matching line number");
    Expect(matches[0].length == 10, "regex search reports match length");

    matches = FindSearchMatches(text, L"id=[a-z]+-[0-9]+", true, &errorMessage);
    Expect(matches.size() == 2, "regex search is case-insensitive");

    matches = FindSearchMatches(text, L"(", true, &errorMessage);
    Expect(matches.empty(), "invalid regex should not return matches");
    Expect(!errorMessage.empty(), "invalid regex should report an error message");
}

void TestDeflateRoundTrip()
{
    const std::vector<unsigned char> input = Bytes("alpha alpha alpha beta beta beta alpha alpha alpha");
    const std::vector<unsigned char> compressed = DeflateFixedHuffman(input);
    const std::vector<unsigned char> inflated = InflateSingleFixedHuffmanBlock(compressed);
    Expect(inflated == input, "fixed-Huffman deflate round-trips repeated log-like text");
    Expect(compressed.size() < input.size(), "repeated text should compress smaller than original");
}

void TestArchiveNames()
{
    std::vector<ZipEntry> entries;
    ZipEntry first{};
    first.entryName = "ApiGateway_100626.log";
    entries.push_back(first);

    ExpectEqual(GetUniqueArchiveName(L"C:\\logs\\ApiGateway_100626.log", entries), L"ApiGateway_100626 (2).log", "GetUniqueArchiveName suffixes duplicate file names");
    ExpectEqual(GetUniqueArchiveName(L"C:\\logs\\InventoryWorker_100626.log", entries), L"InventoryWorker_100626.log", "GetUniqueArchiveName leaves unique names alone");
}

void TestZipArchiveLayout()
{
    std::vector<ZipEntry> entries;
    ZipEntry entry{};
    entry.entryName = "sample.log";
    entry.bytes = Bytes("sample sample sample log line\n");
    entry.compressedBytes = DeflateFixedHuffman(entry.bytes);
    entry.crc32 = CalculateCrc32(entry.bytes);
    entry.compressionMethod = kZipDeflateCompression;
    entries.push_back(entry);

    const std::wstring archivePath = L"spora_test_archive.zip";
    Expect(WriteZipArchive(archivePath, entries), "WriteZipArchive succeeds");

    std::vector<unsigned char> archiveBytes;
    Expect(ReadFileBytes(archivePath, archiveBytes), "test archive can be read back");
    DeleteFileW(archivePath.c_str());

    ExpectEqual(ReadUInt32(archiveBytes, 0), kZipLocalFileHeaderSignature, "local file header signature");
    ExpectEqual(ReadUInt32(archiveBytes, 14), entry.crc32, "local file header CRC");
    Expect(ReadUInt16(archiveBytes, 8) == kZipDeflateCompression, "local file header uses deflate");

    const uint32_t compressedSize = ReadUInt32(archiveBytes, 18);
    const uint32_t uncompressedSize = ReadUInt32(archiveBytes, 22);
    const uint16_t fileNameLength = ReadUInt16(archiveBytes, 26);
    const uint16_t extraLength = ReadUInt16(archiveBytes, 28);
    const size_t compressedOffset = 30 + fileNameLength + extraLength;

    ExpectEqual(uncompressedSize, static_cast<uint32_t>(entry.bytes.size()), "local file header uncompressed size");
    ExpectEqual(compressedSize, static_cast<uint32_t>(entry.compressedBytes.size()), "local file header compressed size");
    Expect(std::memcmp(&archiveBytes[30], entry.entryName.data(), entry.entryName.size()) == 0, "local file header file name");

    const std::vector<unsigned char> compressedFromArchive(
        archiveBytes.begin() + static_cast<std::ptrdiff_t>(compressedOffset),
        archiveBytes.begin() + static_cast<std::ptrdiff_t>(compressedOffset + compressedSize));
    Expect(InflateSingleFixedHuffmanBlock(compressedFromArchive) == entry.bytes, "zip payload inflates to original bytes");

    const size_t centralDirectoryOffset = compressedOffset + compressedSize;
    ExpectEqual(ReadUInt32(archiveBytes, centralDirectoryOffset), kZipCentralDirectorySignature, "central directory signature");
}
}

int main()
{
    try
    {
        TestPathHelpers();
        TestCrc32();
        TestSearchMatches();
        TestDeflateRoundTrip();
        TestArchiveNames();
        TestZipArchiveLayout();
    }
    catch (const std::exception& exception)
    {
        ++g_failedAssertions;
        std::cerr << "FAILED with exception: " << exception.what() << '\n';
    }

    if (g_failedAssertions != 0)
    {
        std::cerr << g_failedAssertions << " assertion(s) failed.\n";
        return 1;
    }

    std::cout << "All tests passed.\n";
    return 0;
}
