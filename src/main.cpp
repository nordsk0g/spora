#include <windows.h>
#include <windowsx.h>
#include <commdlg.h>
#include <commctrl.h>
#include <shlobj.h>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <regex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace
{
constexpr wchar_t kWindowClassName[] = L"SporaWindowClass";
constexpr wchar_t kWindowTitle[] = L"Spora";
constexpr int kOpenFileMenuId = 1001;
constexpr int kOpenFolderMenuId = 1002;
constexpr int kZipCheckedFilesMenuId = 1003;
constexpr int kZipTreeSelectionMenuId = 1004;
constexpr int kWordWrapMenuId = 1101;
constexpr int kSearchEditId = 2001;
constexpr int kSearchButtonId = 2002;
constexpr int kSearchResultsId = 2003;
constexpr int kSearchRegexCheckboxId = 2004;
constexpr int kInitialSidePanelWidth = 240;
constexpr int kMinimumSidePanelWidth = 120;
constexpr int kMinimumContentWidth = 220;
constexpr int kSplitterWidth = 6;
constexpr int kMainPanelPadding = 12;
constexpr int kMainPanelHeaderHeight = 40;
constexpr int kSearchControlHeight = 24;
constexpr int kSearchButtonWidth = 72;
constexpr int kSearchRegexCheckboxWidth = 64;
constexpr int kSearchResultsHeight = 150;
constexpr int kSearchRowHeight = 40;
constexpr int kSidePanelPadding = 12;
constexpr int kSidePanelHeaderHeight = 42;
constexpr int kTreeStateImageSize = 16;
constexpr int kTreeStateImageCount = 3;
constexpr int kTreeCheckboxInset = 1;
constexpr int kTreeCheckboxRight = 14;
constexpr int kTreeCheckboxBottom = 14;
// Tree-view state image indices are 1-based; index 1 is a blank image so
// placeholder rows do not show a checkbox.
constexpr int kTreePlaceholderStateImage = 1;
constexpr int kTreeUncheckedStateImage = 2;
constexpr int kTreeCheckedStateImage = 3;
constexpr int kTreeStateImageShift = 12;
constexpr COLORREF kTreeStateImageMaskColor = RGB(255, 0, 255);
constexpr UINT_PTR kSearchEditSubclassId = 1;
constexpr wchar_t kSettingsSection[] = L"Dialogs";
constexpr wchar_t kLastOpenDirectoryKey[] = L"LastOpenDirectory";
constexpr wchar_t kViewSettingsSection[] = L"View";
constexpr wchar_t kWordWrapKey[] = L"WordWrap";
constexpr int kBitsPerByte = 8;
constexpr int kBitsPerUInt16 = 16;
constexpr uint32_t kLowByteMask = 0xFF;
constexpr uint32_t kLowWordMask = 0xFFFF;
constexpr uint32_t kCrc32InitialValue = 0xFFFFFFFFu;
constexpr uint32_t kCrc32Polynomial = 0xEDB88320u;
constexpr uint16_t kZipVersionNeeded = 20;
constexpr uint16_t kZipUtf8FileNameFlag = 0x0800;
constexpr uint16_t kZipStoreCompression = 0;
constexpr uint16_t kZipDeflateCompression = 8;
constexpr uint16_t kZipNoExtraFieldLength = 0;
constexpr uint16_t kZipNoFileCommentLength = 0;
constexpr uint16_t kZipNoDiskNumber = 0;
constexpr uint16_t kZipNoInternalAttributes = 0;
constexpr uint32_t kZipNoExternalAttributes = 0;
constexpr uint16_t kZipNoArchiveCommentLength = 0;
constexpr uint32_t kZipLocalFileHeaderSignature = 0x04034B50;
constexpr uint32_t kZipCentralDirectorySignature = 0x02014B50;
constexpr uint32_t kZipEndOfCentralDirectorySignature = 0x06054B50;
// The in-tree deflate encoder uses a bounded LZ77 search to keep compression
// deterministic and fast enough for log files without adding a zlib dependency.
constexpr int kDeflateHashSize = 65536;
constexpr int kDeflateWindowSize = 32768;
constexpr int kDeflateMaxCandidateChecks = 128;
constexpr int kDeflateMinMatchLength = 3;
constexpr int kDeflateMaxMatchLength = 258;
constexpr uint16_t kDeflateFinalBlock = 1;
constexpr uint16_t kDeflateFixedHuffmanBlock = 1;
constexpr int kDeflateEndOfBlockSymbol = 256;

// Simple UI state for the resizable left panel.
int g_sidePanelWidth = kInitialSidePanelWidth;
bool g_isResizingSidePanel = false;
bool g_wordWrap = false;
HWND g_textViewer = nullptr;
HWND g_searchEdit = nullptr;
HWND g_searchButton = nullptr;
HWND g_searchRegexCheckbox = nullptr;
HWND g_searchResults = nullptr;
HWND g_fileTree = nullptr;
HIMAGELIST g_fileTreeStateImages = nullptr;
HTREEITEM g_openedFilesRoot = nullptr;
std::wstring g_currentLogText;
std::wstring g_currentLogPath;
std::vector<int> g_searchResultPositions;
std::vector<int> g_searchResultLengths;
std::vector<std::unique_ptr<std::wstring>> g_treeFilePaths;

struct SearchState
{
    std::wstring query;
    int selectedResultIndex = -1;
    bool regexEnabled = false;
};

std::unordered_map<std::wstring, SearchState> g_searchStatesByPath;

struct SearchMatch
{
    int lineNumber = 0;
    int position = 0;
    int length = 0;
    std::wstring lineText;
};

struct ZipEntry
{
    std::wstring sourcePath;
    std::string entryName;
    std::vector<unsigned char> bytes;
    std::vector<unsigned char> compressedBytes;
    uint32_t crc32 = 0;
    uint32_t localHeaderOffset = 0;
    uint16_t modifiedTime = 0;
    uint16_t modifiedDate = 0;
    uint16_t compressionMethod = kZipStoreCompression;
};

struct DeflateBitWriter
{
    std::vector<unsigned char> bytes;
    uint32_t bitBuffer = 0;
    int bitCount = 0;
};

struct DeflateMatch
{
    int length = 0;
    int distance = 0;
};

int ClampSidePanelWidth(HWND window, int width)
{
    RECT clientRect;
    GetClientRect(window, &clientRect);

    const int clientWidth = clientRect.right - clientRect.left;
    const int maximumWidth = clientWidth - kSplitterWidth - kMinimumContentWidth;

    // Keep at least some usable space for the main content area.
    if (maximumWidth < kMinimumSidePanelWidth)
    {
        return clientWidth > kSplitterWidth ? clientWidth - kSplitterWidth : 0;
    }

    if (width < kMinimumSidePanelWidth)
    {
        return kMinimumSidePanelWidth;
    }

    if (width > maximumWidth)
    {
        return maximumWidth;
    }

    return width;
}

// Layout helpers derive each region from the current client size.
RECT GetSidePanelRect(HWND window)
{
    RECT clientRect;
    GetClientRect(window, &clientRect);

    return RECT{
        clientRect.left,
        clientRect.top,
        clientRect.left + g_sidePanelWidth,
        clientRect.bottom};
}

RECT GetSplitterRect(HWND window)
{
    RECT sidePanelRect = GetSidePanelRect(window);

    return RECT{
        sidePanelRect.right,
        sidePanelRect.top,
        sidePanelRect.right + kSplitterWidth,
        sidePanelRect.bottom};
}

RECT GetContentRect(HWND window)
{
    RECT clientRect;
    RECT splitterRect = GetSplitterRect(window);
    GetClientRect(window, &clientRect);

    return RECT{
        splitterRect.right,
        clientRect.top,
        clientRect.right,
        clientRect.bottom};
}

RECT GetMainPanelRect(HWND window)
{
    RECT contentRect = GetContentRect(window);

    return RECT{
        contentRect.left + kMainPanelPadding,
        contentRect.top + kMainPanelPadding,
        contentRect.right - kMainPanelPadding,
        contentRect.bottom - kMainPanelPadding};
}

RECT GetTextViewerRect(HWND window)
{
    RECT mainPanelRect = GetMainPanelRect(window);
    const int searchTop = mainPanelRect.bottom - kSearchResultsHeight - kSearchRowHeight;

    return RECT{
        mainPanelRect.left + 1,
        mainPanelRect.top + kMainPanelHeaderHeight,
        mainPanelRect.right - 1,
        searchTop};
}

RECT GetMainPanelHeaderRect(HWND window)
{
    RECT mainPanelRect = GetMainPanelRect(window);

    return RECT{
        mainPanelRect.left + 12,
        mainPanelRect.top + 8,
        mainPanelRect.right - 12,
        mainPanelRect.top + kMainPanelHeaderHeight};
}

RECT GetSearchEditRect(HWND window)
{
    RECT mainPanelRect = GetMainPanelRect(window);
    const int buttonRight = mainPanelRect.right - 12;
    const int buttonLeft = buttonRight - kSearchButtonWidth;
    const int regexRight = buttonLeft - 6;
    const int regexLeft = regexRight - kSearchRegexCheckboxWidth;
    const int editLeft = mainPanelRect.left + 72;
    const int editRight = regexLeft - 6;
    const int searchTop = mainPanelRect.bottom - kSearchResultsHeight - kSearchRowHeight;
    const int controlTop = searchTop + 8;

    return RECT{
        editLeft,
        controlTop,
        editRight > editLeft ? editRight : editLeft,
        controlTop + kSearchControlHeight};
}

RECT GetSearchRegexCheckboxRect(HWND window)
{
    RECT mainPanelRect = GetMainPanelRect(window);
    const int buttonRight = mainPanelRect.right - 12;
    const int buttonLeft = buttonRight - kSearchButtonWidth;
    const int regexRight = buttonLeft - 6;
    const int searchTop = mainPanelRect.bottom - kSearchResultsHeight - kSearchRowHeight;
    const int controlTop = searchTop + 8;

    return RECT{
        regexRight - kSearchRegexCheckboxWidth,
        controlTop,
        regexRight,
        controlTop + kSearchControlHeight};
}

RECT GetSearchButtonRect(HWND window)
{
    RECT mainPanelRect = GetMainPanelRect(window);
    const int buttonRight = mainPanelRect.right - 12;
    const int searchTop = mainPanelRect.bottom - kSearchResultsHeight - kSearchRowHeight;
    const int controlTop = searchTop + 8;

    return RECT{
        buttonRight - kSearchButtonWidth,
        controlTop,
        buttonRight,
        controlTop + kSearchControlHeight};
}

RECT GetSearchResultsRect(HWND window)
{
    RECT mainPanelRect = GetMainPanelRect(window);

    return RECT{
        mainPanelRect.left + 1,
        mainPanelRect.bottom - kSearchResultsHeight,
        mainPanelRect.right - 1,
        mainPanelRect.bottom - 1};
}

RECT GetFileTreeRect(HWND window)
{
    RECT sidePanelRect = GetSidePanelRect(window);

    return RECT{
        sidePanelRect.left + kSidePanelPadding,
        sidePanelRect.top + kSidePanelHeaderHeight,
        sidePanelRect.right - kSidePanelPadding,
        sidePanelRect.bottom - kSidePanelPadding};
}

bool IsPointInsideRect(const RECT& rect, POINT point)
{
    return point.x >= rect.left && point.x < rect.right &&
           point.y >= rect.top && point.y < rect.bottom;
}

RECT GetResizeDirtyRect(HWND window, int oldSidePanelWidth, int newSidePanelWidth)
{
    RECT clientRect;
    GetClientRect(window, &clientRect);

    const int dirtyLeft = oldSidePanelWidth < newSidePanelWidth
        ? oldSidePanelWidth
        : newSidePanelWidth;

    return RECT{
        dirtyLeft,
        clientRect.top,
        clientRect.right,
        clientRect.bottom};
}

std::wstring GetFileNameFromPath(const std::wstring& path)
{
    const size_t separator = path.find_last_of(L"\\/");
    if (separator == std::wstring::npos)
    {
        return path;
    }

    return path.substr(separator + 1);
}

std::wstring GetFileExtension(const std::wstring& path)
{
    const std::wstring fileName = GetFileNameFromPath(path);
    const size_t dot = fileName.find_last_of(L'.');
    if (dot == std::wstring::npos)
    {
        return {};
    }

    std::wstring extension = fileName.substr(dot);
    for (wchar_t& character : extension)
    {
        character = static_cast<wchar_t>(towlower(character));
    }

    return extension;
}

std::wstring GetFileNameWithoutExtension(const std::wstring& path)
{
    const std::wstring fileName = GetFileNameFromPath(path);
    const size_t dot = fileName.find_last_of(L'.');
    if (dot == std::wstring::npos)
    {
        return fileName;
    }

    return fileName.substr(0, dot);
}

bool IsAllDigits(const std::wstring& text)
{
    if (text.empty())
    {
        return false;
    }

    for (wchar_t character : text)
    {
        if (character < L'0' || character > L'9')
        {
            return false;
        }
    }

    return true;
}

std::wstring GetLogGroupName(const std::wstring& path)
{
    const std::wstring baseName = GetFileNameWithoutExtension(path);
    const size_t underscore = baseName.find_last_of(L'_');
    if (underscore != std::wstring::npos && IsAllDigits(baseName.substr(underscore + 1)))
    {
        return baseName.substr(0, underscore);
    }

    return baseName;
}

bool IsSupportedLogFile(const std::wstring& path)
{
    const std::wstring extension = GetFileExtension(path);
    return extension == L".log" || extension == L".txt";
}

std::wstring ToLower(std::wstring text)
{
    for (wchar_t& character : text)
    {
        character = static_cast<wchar_t>(towlower(character));
    }

    return text;
}

std::wstring JoinPath(const std::wstring& folder, const std::wstring& child)
{
    if (folder.empty() || folder.back() == L'\\' || folder.back() == L'/')
    {
        return folder + child;
    }

    return folder + L"\\" + child;
}

std::wstring GetParentDirectory(const std::wstring& path)
{
    const size_t separator = path.find_last_of(L"\\/");
    if (separator == std::wstring::npos)
    {
        return {};
    }

    return path.substr(0, separator);
}

std::wstring GetSettingsFilePath()
{
    wchar_t appDataPath[MAX_PATH]{};
    const DWORD length = GetEnvironmentVariableW(L"APPDATA", appDataPath, MAX_PATH);
    if (length == 0 || length >= MAX_PATH)
    {
        return L"Spora.ini";
    }

    const std::wstring settingsFolder = JoinPath(appDataPath, L"Spora");
    CreateDirectoryW(settingsFolder.c_str(), nullptr);
    return JoinPath(settingsFolder, L"settings.ini");
}

std::wstring ReadLastOpenDirectory()
{
    wchar_t directory[MAX_PATH]{};
    GetPrivateProfileStringW(
        kSettingsSection,
        kLastOpenDirectoryKey,
        L"",
        directory,
        MAX_PATH,
        GetSettingsFilePath().c_str());

    return directory;
}

void WriteLastOpenDirectory(const std::wstring& directory)
{
    if (directory.empty())
    {
        return;
    }

    WritePrivateProfileStringW(
        kSettingsSection,
        kLastOpenDirectoryKey,
        directory.c_str(),
        GetSettingsFilePath().c_str());
}

bool ReadWordWrapSetting()
{
    return GetPrivateProfileIntW(
        kViewSettingsSection,
        kWordWrapKey,
        0,
        GetSettingsFilePath().c_str()) != 0;
}

void WriteWordWrapSetting(bool enabled)
{
    WritePrivateProfileStringW(
        kViewSettingsSection,
        kWordWrapKey,
        enabled ? L"1" : L"0",
        GetSettingsFilePath().c_str());
}

std::string WideStringToUtf8(const std::wstring& text)
{
    if (text.empty())
    {
        return {};
    }

    const int requiredLength = WideCharToMultiByte(
        CP_UTF8,
        0,
        text.c_str(),
        static_cast<int>(text.size()),
        nullptr,
        0,
        nullptr,
        nullptr);

    std::string result(static_cast<size_t>(requiredLength), '\0');
    WideCharToMultiByte(
        CP_UTF8,
        0,
        text.c_str(),
        static_cast<int>(text.size()),
        result.data(),
        requiredLength,
        nullptr,
        nullptr);

    return result;
}

uint32_t CalculateCrc32(const std::vector<unsigned char>& bytes)
{
    uint32_t crc = kCrc32InitialValue;

    for (unsigned char byte : bytes)
    {
        crc ^= byte;
        for (int bit = 0; bit < kBitsPerByte; ++bit)
        {
            crc = (crc >> 1) ^ (kCrc32Polynomial & static_cast<uint32_t>(-(static_cast<int>(crc) & 1)));
        }
    }

    return ~crc;
}

uint16_t ReverseBits(uint16_t value, int bitCount)
{
    uint16_t reversed = 0;
    for (int bit = 0; bit < bitCount; ++bit)
    {
        reversed = static_cast<uint16_t>((reversed << 1) | (value & 1));
        value >>= 1;
    }

    return reversed;
}

void WriteDeflateBits(DeflateBitWriter& writer, uint16_t value, int bitCount)
{
    writer.bitBuffer |= static_cast<uint32_t>(value) << writer.bitCount;
    writer.bitCount += bitCount;

    while (writer.bitCount >= kBitsPerByte)
    {
        writer.bytes.push_back(static_cast<unsigned char>(writer.bitBuffer & kLowByteMask));
        writer.bitBuffer >>= kBitsPerByte;
        writer.bitCount -= kBitsPerByte;
    }
}

void FlushDeflateBits(DeflateBitWriter& writer)
{
    if (writer.bitCount > 0)
    {
        writer.bytes.push_back(static_cast<unsigned char>(writer.bitBuffer & kLowByteMask));
        writer.bitBuffer = 0;
        writer.bitCount = 0;
    }
}

void WriteFixedHuffmanSymbol(DeflateBitWriter& writer, int symbol)
{
    // These bit patterns are the fixed Huffman code ranges defined by DEFLATE.
    if (symbol <= 143)
    {
        WriteDeflateBits(writer, ReverseBits(static_cast<uint16_t>(0x30 + symbol), kBitsPerByte), kBitsPerByte);
    }
    else if (symbol <= 255)
    {
        WriteDeflateBits(writer, ReverseBits(static_cast<uint16_t>(0x190 + symbol - 144), 9), 9);
    }
    else if (symbol <= 279)
    {
        WriteDeflateBits(writer, ReverseBits(static_cast<uint16_t>(symbol - 256), 7), 7);
    }
    else
    {
        WriteDeflateBits(writer, ReverseBits(static_cast<uint16_t>(0xC0 + symbol - 280), 8), 8);
    }
}

void WriteDeflateLength(DeflateBitWriter& writer, int length)
{
    // Length and distance tables come directly from the DEFLATE specification.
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

    for (int index = 0; index < 29; ++index)
    {
        const int nextBase = index == 28 ? 259 : kLengthBases[index + 1];
        if (length < nextBase)
        {
            WriteFixedHuffmanSymbol(writer, 257 + index);
            WriteDeflateBits(writer, static_cast<uint16_t>(length - kLengthBases[index]), kLengthExtraBits[index]);
            return;
        }
    }
}

void WriteDeflateDistance(DeflateBitWriter& writer, int distance)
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

    for (int index = 0; index < 30; ++index)
    {
        const int nextBase = index == 29 ? 32769 : kDistanceBases[index + 1];
        if (distance < nextBase)
        {
            WriteDeflateBits(writer, ReverseBits(static_cast<uint16_t>(index), 5), 5);
            WriteDeflateBits(writer, static_cast<uint16_t>(distance - kDistanceBases[index]), kDistanceExtraBits[index]);
            return;
        }
    }
}

uint32_t GetDeflateHash(const std::vector<unsigned char>& bytes, size_t offset)
{
    return ((static_cast<uint32_t>(bytes[offset]) << 8) ^
            (static_cast<uint32_t>(bytes[offset + 1]) << 4) ^
            static_cast<uint32_t>(bytes[offset + 2])) & (kDeflateHashSize - 1);
}

void InsertDeflatePosition(
    const std::vector<unsigned char>& input,
    size_t position,
    std::vector<int>& hashHead,
    std::vector<int>& previous)
{
    if (position + kDeflateMinMatchLength - 1 >= input.size())
    {
        return;
    }

    const uint32_t hash = GetDeflateHash(input, position);
    previous[position] = hashHead[hash];
    hashHead[hash] = static_cast<int>(position);
}

DeflateMatch FindBestDeflateMatch(
    const std::vector<unsigned char>& input,
    size_t position,
    const std::vector<int>& hashHead,
    const std::vector<int>& previous)
{
    DeflateMatch bestMatch{};
    if (position + kDeflateMinMatchLength - 1 >= input.size())
    {
        return bestMatch;
    }

    const uint32_t hash = GetDeflateHash(input, position);
    int candidate = hashHead[hash];
    int checkedCandidates = 0;

    while (candidate >= 0 &&
           position - static_cast<size_t>(candidate) <= kDeflateWindowSize &&
           checkedCandidates < kDeflateMaxCandidateChecks)
    {
        int length = 0;
        while (length < kDeflateMaxMatchLength &&
               position + static_cast<size_t>(length) < input.size() &&
               input[static_cast<size_t>(candidate) + static_cast<size_t>(length)] == input[position + static_cast<size_t>(length)])
        {
            ++length;
        }

        if (length > bestMatch.length && length >= kDeflateMinMatchLength)
        {
            bestMatch.length = length;
            bestMatch.distance = static_cast<int>(position - static_cast<size_t>(candidate));
            if (bestMatch.length == kDeflateMaxMatchLength)
            {
                break;
            }
        }

        candidate = previous[static_cast<size_t>(candidate)];
        ++checkedCandidates;
    }

    return bestMatch;
}

std::vector<unsigned char> DeflateFixedHuffman(const std::vector<unsigned char>& input)
{
    // Fixed-Huffman DEFLATE keeps the encoder compact and dependency-free while still
    // producing normal method-8 ZIP entries understood by common archive tools.
    DeflateBitWriter writer{};
    WriteDeflateBits(writer, kDeflateFinalBlock, 1);
    WriteDeflateBits(writer, kDeflateFixedHuffmanBlock, 2);

    if (input.empty())
    {
        WriteFixedHuffmanSymbol(writer, kDeflateEndOfBlockSymbol);
        FlushDeflateBits(writer);
        return writer.bytes;
    }

    std::vector<int> hashHead(kDeflateHashSize, -1);
    std::vector<int> previous(input.size(), -1);

    size_t position = 0;
    while (position < input.size())
    {
        const DeflateMatch match = FindBestDeflateMatch(input, position, hashHead, previous);
        InsertDeflatePosition(input, position, hashHead, previous);

        if (match.length >= kDeflateMinMatchLength)
        {
            WriteDeflateLength(writer, match.length);
            WriteDeflateDistance(writer, match.distance);

            const size_t end = position + static_cast<size_t>(match.length);
            for (size_t skipped = position + 1; skipped < end; ++skipped)
            {
                InsertDeflatePosition(input, skipped, hashHead, previous);
            }
            position = end;
        }
        else
        {
            WriteFixedHuffmanSymbol(writer, input[position]);
            ++position;
        }
    }

    WriteFixedHuffmanSymbol(writer, kDeflateEndOfBlockSymbol);
    FlushDeflateBits(writer);
    return writer.bytes;
}

bool ReadFileBytes(const std::wstring& path, std::vector<unsigned char>& bytes)
{
    std::ifstream file(path.c_str(), std::ios::binary);
    if (!file)
    {
        return false;
    }

    bytes.assign(
        std::istreambuf_iterator<char>(file),
        std::istreambuf_iterator<char>());
    return true;
}

bool GetFileDosDateTime(const std::wstring& path, uint16_t& dosDate, uint16_t& dosTime)
{
    WIN32_FILE_ATTRIBUTE_DATA attributes{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &attributes))
    {
        return false;
    }

    FILETIME localFileTime{};
    if (!FileTimeToLocalFileTime(&attributes.ftLastWriteTime, &localFileTime))
    {
        return false;
    }

    WORD fileDate = 0;
    WORD fileTime = 0;
    if (!FileTimeToDosDateTime(&localFileTime, &fileDate, &fileTime))
    {
        return false;
    }

    dosDate = fileDate;
    dosTime = fileTime;
    return true;
}

std::wstring GetUniqueArchiveName(const std::wstring& path, const std::vector<ZipEntry>& entries)
{
    const std::wstring fileName = GetFileNameFromPath(path);
    std::wstring candidate = fileName;
    int suffix = 2;

    for (;;)
    {
        bool exists = false;
        const std::string candidateUtf8 = WideStringToUtf8(candidate);

        for (const ZipEntry& entry : entries)
        {
            if (entry.entryName == candidateUtf8)
            {
                exists = true;
                break;
            }
        }

        if (!exists)
        {
            return candidate;
        }

        const size_t dot = fileName.find_last_of(L'.');
        if (dot == std::wstring::npos)
        {
            candidate = fileName + L" (" + std::to_wstring(suffix) + L")";
        }
        else
        {
            candidate = fileName.substr(0, dot) + L" (" + std::to_wstring(suffix) + L")" + fileName.substr(dot);
        }

        ++suffix;
    }
}

void WriteUInt16(std::ofstream& file, uint16_t value)
{
    file.put(static_cast<char>(value & kLowByteMask));
    file.put(static_cast<char>((value >> kBitsPerByte) & kLowByteMask));
}

void WriteUInt32(std::ofstream& file, uint32_t value)
{
    WriteUInt16(file, static_cast<uint16_t>(value & kLowWordMask));
    WriteUInt16(file, static_cast<uint16_t>((value >> kBitsPerUInt16) & kLowWordMask));
}

void WriteZipLocalFileHeader(std::ofstream& archive, const ZipEntry& entry)
{
    WriteUInt32(archive, kZipLocalFileHeaderSignature);
    WriteUInt16(archive, kZipVersionNeeded);
    WriteUInt16(archive, kZipUtf8FileNameFlag);
    WriteUInt16(archive, entry.compressionMethod);
    WriteUInt16(archive, entry.modifiedTime);
    WriteUInt16(archive, entry.modifiedDate);
    WriteUInt32(archive, entry.crc32);
    WriteUInt32(archive, static_cast<uint32_t>(entry.compressedBytes.size()));
    WriteUInt32(archive, static_cast<uint32_t>(entry.bytes.size()));
    WriteUInt16(archive, static_cast<uint16_t>(entry.entryName.size()));
    WriteUInt16(archive, kZipNoExtraFieldLength);
    archive.write(entry.entryName.data(), static_cast<std::streamsize>(entry.entryName.size()));
}

void WriteZipCentralDirectoryHeader(std::ofstream& archive, const ZipEntry& entry)
{
    WriteUInt32(archive, kZipCentralDirectorySignature);
    WriteUInt16(archive, kZipVersionNeeded);
    WriteUInt16(archive, kZipVersionNeeded);
    WriteUInt16(archive, kZipUtf8FileNameFlag);
    WriteUInt16(archive, entry.compressionMethod);
    WriteUInt16(archive, entry.modifiedTime);
    WriteUInt16(archive, entry.modifiedDate);
    WriteUInt32(archive, entry.crc32);
    WriteUInt32(archive, static_cast<uint32_t>(entry.compressedBytes.size()));
    WriteUInt32(archive, static_cast<uint32_t>(entry.bytes.size()));
    WriteUInt16(archive, static_cast<uint16_t>(entry.entryName.size()));
    WriteUInt16(archive, kZipNoExtraFieldLength);
    WriteUInt16(archive, kZipNoFileCommentLength);
    WriteUInt16(archive, kZipNoDiskNumber);
    WriteUInt16(archive, kZipNoInternalAttributes);
    WriteUInt32(archive, kZipNoExternalAttributes);
    WriteUInt32(archive, entry.localHeaderOffset);
    archive.write(entry.entryName.data(), static_cast<std::streamsize>(entry.entryName.size()));
}

void WriteZipEndOfCentralDirectory(
    std::ofstream& archive,
    uint16_t entryCount,
    uint32_t centralDirectorySize,
    uint32_t centralDirectoryOffset)
{
    WriteUInt32(archive, kZipEndOfCentralDirectorySignature);
    WriteUInt16(archive, kZipNoDiskNumber);
    WriteUInt16(archive, kZipNoDiskNumber);
    WriteUInt16(archive, entryCount);
    WriteUInt16(archive, entryCount);
    WriteUInt32(archive, centralDirectorySize);
    WriteUInt32(archive, centralDirectoryOffset);
    WriteUInt16(archive, kZipNoArchiveCommentLength);
}

bool WriteZipArchive(const std::wstring& destinationPath, std::vector<ZipEntry>& entries)
{
    std::ofstream archive(destinationPath.c_str(), std::ios::binary);
    if (!archive)
    {
        return false;
    }

    // ZIP stores per-file metadata twice: once beside the payload and once in
    // the central directory. Keep the writes parallel so header fields stay in sync.
    for (ZipEntry& entry : entries)
    {
        entry.localHeaderOffset = static_cast<uint32_t>(archive.tellp());
        WriteZipLocalFileHeader(archive, entry);
        archive.write(reinterpret_cast<const char*>(entry.compressedBytes.data()), static_cast<std::streamsize>(entry.compressedBytes.size()));
    }

    const uint32_t centralDirectoryOffset = static_cast<uint32_t>(archive.tellp());

    for (const ZipEntry& entry : entries)
    {
        WriteZipCentralDirectoryHeader(archive, entry);
    }

    const uint32_t centralDirectorySize = static_cast<uint32_t>(archive.tellp()) - centralDirectoryOffset;
    WriteZipEndOfCentralDirectory(
        archive,
        static_cast<uint16_t>(entries.size()),
        centralDirectorySize,
        centralDirectoryOffset);

    return archive.good();
}

bool PrepareZipEntries(HWND window, const std::vector<std::wstring>& paths, std::vector<ZipEntry>& entries)
{
    entries.clear();
    entries.reserve(paths.size());

    for (const std::wstring& path : paths)
    {
        ZipEntry entry{};
        entry.sourcePath = path;
        entry.entryName = WideStringToUtf8(GetUniqueArchiveName(path, entries));

        if (!ReadFileBytes(path, entry.bytes))
        {
            const std::wstring message = L"Could not read this file:\n" + path;
            MessageBoxW(window, message.c_str(), kWindowTitle, MB_ICONERROR | MB_OK);
            return false;
        }

        if (!GetFileDosDateTime(path, entry.modifiedDate, entry.modifiedTime))
        {
            entry.modifiedDate = 0;
            entry.modifiedTime = 0;
        }

        entry.crc32 = CalculateCrc32(entry.bytes);
        entry.compressedBytes = DeflateFixedHuffman(entry.bytes);
        entry.compressionMethod = kZipDeflateCompression;
        entries.push_back(std::move(entry));
    }

    return true;
}

int GetTreeItemStateImageIndex(HWND tree, HTREEITEM item)
{
    TVITEMW treeItem{};
    treeItem.mask = TVIF_STATE;
    treeItem.hItem = item;
    treeItem.stateMask = TVIS_STATEIMAGEMASK;

    if (!TreeView_GetItem(tree, &treeItem))
    {
        return 0;
    }

    return static_cast<int>((treeItem.state & TVIS_STATEIMAGEMASK) >> kTreeStateImageShift);
}

void SetTreeItemStateImage(HWND tree, HTREEITEM item, int stateImage)
{
    TVITEMW treeItem{};
    treeItem.mask = TVIF_STATE;
    treeItem.hItem = item;
    treeItem.stateMask = TVIS_STATEIMAGEMASK;
    treeItem.state = INDEXTOSTATEIMAGEMASK(stateImage);
    TreeView_SetItem(tree, &treeItem);
}

const std::wstring* GetTreeItemPath(HWND tree, HTREEITEM item)
{
    TVITEMW treeItem{};
    treeItem.mask = TVIF_PARAM;
    treeItem.hItem = item;

    if (item == nullptr || !TreeView_GetItem(tree, &treeItem) || treeItem.lParam == 0)
    {
        return nullptr;
    }

    return reinterpret_cast<const std::wstring*>(treeItem.lParam);
}

bool IsTreeItemCheckable(HWND tree, HTREEITEM item)
{
    return GetTreeItemStateImageIndex(tree, item) != kTreePlaceholderStateImage;
}

bool IsTreeItemChecked(HWND tree, HTREEITEM item)
{
    return GetTreeItemStateImageIndex(tree, item) == kTreeCheckedStateImage;
}

void SetTreeItemChecked(HWND tree, HTREEITEM item, bool checked)
{
    if (item == nullptr || !IsTreeItemCheckable(tree, item))
    {
        return;
    }

    SetTreeItemStateImage(tree, item, checked ? kTreeCheckedStateImage : kTreeUncheckedStateImage);
}

void SetTreeItemAndChildrenChecked(HWND tree, HTREEITEM item, bool checked)
{
    SetTreeItemChecked(tree, item, checked);

    for (HTREEITEM child = TreeView_GetChild(tree, item);
         child != nullptr;
         child = TreeView_GetNextSibling(tree, child))
    {
        SetTreeItemAndChildrenChecked(tree, child, checked);
    }
}

void ToggleTreeItemChecked(HWND tree, HTREEITEM item)
{
    if (item == nullptr || !IsTreeItemCheckable(tree, item))
    {
        return;
    }

    SetTreeItemAndChildrenChecked(tree, item, !IsTreeItemChecked(tree, item));
}

void CollectCheckedFilePaths(HWND tree, HTREEITEM item, std::vector<std::wstring>& paths)
{
    for (HTREEITEM current = item;
         current != nullptr;
         current = TreeView_GetNextSibling(tree, current))
    {
        const bool isChecked = IsTreeItemChecked(tree, current);
        const std::wstring* path = GetTreeItemPath(tree, current);
        if (path != nullptr && isChecked)
        {
            paths.push_back(*path);
        }

        CollectCheckedFilePaths(tree, TreeView_GetChild(tree, current), paths);
    }
}

void CollectTreeItemFilePaths(HWND tree, HTREEITEM item, std::vector<std::wstring>& paths)
{
    if (item == nullptr)
    {
        return;
    }

    const std::wstring* path = GetTreeItemPath(tree, item);
    if (path != nullptr)
    {
        paths.push_back(*path);
        return;
    }

    for (HTREEITEM child = TreeView_GetChild(tree, item);
         child != nullptr;
         child = TreeView_GetNextSibling(tree, child))
    {
        CollectTreeItemFilePaths(tree, child, paths);
    }
}

std::wstring* StoreTreeFilePath(const std::wstring& path)
{
    g_treeFilePaths.push_back(std::make_unique<std::wstring>(path));
    return g_treeFilePaths.back().get();
}

void ResetFileTree()
{
    TreeView_DeleteAllItems(g_fileTree);
    g_treeFilePaths.clear();
    g_openedFilesRoot = nullptr;
}

HTREEITEM InsertTreeItem(HWND tree, HTREEITEM parent, const std::wstring& label, std::wstring* filePath)
{
    TVINSERTSTRUCTW insert{};
    insert.hParent = parent;
    insert.hInsertAfter = TVI_LAST;
    insert.item.mask = TVIF_TEXT | TVIF_PARAM | TVIF_STATE;
    insert.item.pszText = const_cast<wchar_t*>(label.c_str());
    insert.item.lParam = reinterpret_cast<LPARAM>(filePath);
    insert.item.stateMask = TVIS_STATEIMAGEMASK;
    insert.item.state = INDEXTOSTATEIMAGEMASK(kTreeUncheckedStateImage);

    return TreeView_InsertItem(tree, &insert);
}

HTREEITEM InsertPlaceholderTreeItem(HWND tree, const std::wstring& label)
{
    HTREEITEM item = InsertTreeItem(tree, nullptr, label, nullptr);
    SetTreeItemStateImage(tree, item, kTreePlaceholderStateImage);

    return item;
}

std::wstring GetTreeItemText(HWND tree, HTREEITEM item)
{
    wchar_t text[MAX_PATH]{};

    TVITEMW treeItem{};
    treeItem.mask = TVIF_TEXT;
    treeItem.hItem = item;
    treeItem.pszText = text;
    treeItem.cchTextMax = MAX_PATH;

    if (!TreeView_GetItem(tree, &treeItem))
    {
        return {};
    }

    return text;
}

HTREEITEM FindOrCreateGroupItem(HWND tree, HTREEITEM parent, const std::wstring& groupName)
{
    for (HTREEITEM child = TreeView_GetChild(tree, parent);
         child != nullptr;
         child = TreeView_GetNextSibling(tree, child))
    {
        if (GetTreeItemPath(tree, child) == nullptr &&
            GetTreeItemText(tree, child) == groupName)
        {
            return child;
        }
    }

    return InsertTreeItem(tree, parent, groupName, nullptr);
}

HTREEITEM InsertGroupedLogFile(HWND tree, HTREEITEM parent, const std::wstring& path)
{
    HTREEITEM groupItem = FindOrCreateGroupItem(tree, parent, GetLogGroupName(path));
    HTREEITEM fileItem = InsertTreeItem(tree, groupItem, GetFileNameFromPath(path), StoreTreeFilePath(path));

    TreeView_Expand(tree, parent, TVE_EXPAND);
    TreeView_Expand(tree, groupItem, TVE_EXPAND);

    return fileItem;
}

std::wstring ConvertTextToWideString(const std::vector<char>& bytes)
{
    if (bytes.empty())
    {
        return {};
    }

    // Prefer UTF-8, then fall back to the system ANSI code page for older logs.
    int requiredLength = MultiByteToWideChar(
        CP_UTF8,
        MB_ERR_INVALID_CHARS,
        bytes.data(),
        static_cast<int>(bytes.size()),
        nullptr,
        0);

    UINT codePage = CP_UTF8;
    DWORD flags = MB_ERR_INVALID_CHARS;
    if (requiredLength == 0)
    {
        codePage = CP_ACP;
        flags = 0;
        requiredLength = MultiByteToWideChar(
            codePage,
            flags,
            bytes.data(),
            static_cast<int>(bytes.size()),
            nullptr,
            0);
    }

    std::wstring text(static_cast<size_t>(requiredLength), L'\0');
    MultiByteToWideChar(
        codePage,
        flags,
        bytes.data(),
        static_cast<int>(bytes.size()),
        text.data(),
        requiredLength);

    return text;
}

void ClearSearchResults()
{
    g_searchResultPositions.clear();
    g_searchResultLengths.clear();

    if (g_searchResults != nullptr)
    {
        SendMessageW(g_searchResults, LB_RESETCONTENT, 0, 0);
    }
}

std::wstring GetWindowTextString(HWND control)
{
    const int length = GetWindowTextLengthW(control);
    std::wstring text(static_cast<size_t>(length + 1), L'\0');
    GetWindowTextW(control, text.data(), length + 1);
    text.resize(static_cast<size_t>(length));
    return text;
}

void SelectTextViewerRange(int start, int length)
{
    SetFocus(g_textViewer);
    SendMessageW(g_textViewer, EM_SETSEL, start, start + length);
    SendMessageW(g_textViewer, EM_SCROLLCARET, 0, 0);
}

bool IsSearchRegexEnabled()
{
    return g_searchRegexCheckbox != nullptr &&
        SendMessageW(g_searchRegexCheckbox, BM_GETCHECK, 0, 0) == BST_CHECKED;
}

std::vector<SearchMatch> FindSearchMatches(
    const std::wstring& text,
    const std::wstring& query,
    bool regexEnabled,
    std::wstring* errorMessage = nullptr)
{
    std::vector<SearchMatch> matches;
    if (text.empty() || query.empty())
    {
        return matches;
    }

    std::wregex regexPattern;
    if (regexEnabled)
    {
        try
        {
            regexPattern = std::wregex(query, std::regex_constants::icase);
        }
        catch (const std::regex_error& error)
        {
            if (errorMessage != nullptr)
            {
                errorMessage->assign(error.what(), error.what() + std::strlen(error.what()));
            }
            return matches;
        }
    }

    const std::wstring lowerText = regexEnabled ? std::wstring{} : ToLower(text);
    const std::wstring lowerQuery = regexEnabled ? std::wstring{} : ToLower(query);
    size_t lineStart = 0;
    int lineNumber = 1;

    while (lineStart < text.size())
    {
        size_t lineEnd = text.find(L'\n', lineStart);
        if (lineEnd == std::wstring::npos)
        {
            lineEnd = text.size();
        }

        std::wstring line = text.substr(lineStart, lineEnd - lineStart);
        if (!line.empty() && line.back() == L'\r')
        {
            line.pop_back();
        }

        size_t matchOffset = std::wstring::npos;
        size_t matchLength = query.size();

        if (regexEnabled)
        {
            std::wsmatch match;
            if (std::regex_search(line, match, regexPattern))
            {
                matchOffset = static_cast<size_t>(match.position());
                matchLength = static_cast<size_t>(match.length());
            }
        }
        else
        {
            const std::wstring lowerLine = lowerText.substr(lineStart, lineEnd - lineStart);
            matchOffset = lowerLine.find(lowerQuery);
        }

        if (matchOffset != std::wstring::npos)
        {
            matches.push_back(SearchMatch{
                lineNumber,
                static_cast<int>(lineStart + matchOffset),
                static_cast<int>(matchLength),
                line});
        }

        lineStart = lineEnd + 1;
        ++lineNumber;
    }

    return matches;
}

void RunSearch()
{
    ClearSearchResults();

    const std::wstring query = GetWindowTextString(g_searchEdit);
    if (query.empty() || g_currentLogText.empty())
    {
        return;
    }

    std::wstring errorMessage;
    const std::vector<SearchMatch> matches = FindSearchMatches(
        g_currentLogText,
        query,
        IsSearchRegexEnabled(),
        &errorMessage);

    if (!errorMessage.empty())
    {
        const std::wstring itemText = L"Invalid regex: " + errorMessage;
        SendMessageW(g_searchResults, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(itemText.c_str()));
        return;
    }

    for (const SearchMatch& match : matches)
    {
        const std::wstring itemText = L"Line " + std::to_wstring(match.lineNumber) + L": " + match.lineText;
        const int itemIndex = static_cast<int>(
            SendMessageW(g_searchResults, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(itemText.c_str())));

        if (itemIndex >= 0)
        {
            g_searchResultPositions.push_back(match.position);
            g_searchResultLengths.push_back(match.length);
        }
    }

    if (g_searchResultPositions.empty())
    {
        SendMessageW(g_searchResults, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"No matches found"));
        return;
    }

    SendMessageW(g_searchResults, LB_SETCURSEL, 0, 0);
    SelectTextViewerRange(matches.front().position, matches.front().length);
    SetFocus(g_searchEdit);
}

LRESULT CALLBACK SearchEditProc(HWND edit, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR subclassId, DWORD_PTR)
{
    switch (message)
    {
    case WM_KEYDOWN:
        if (wParam == VK_RETURN)
        {
            RunSearch();
            return 0;
        }

        if (wParam == L'A' && (GetKeyState(VK_CONTROL) & 0x8000) != 0)
        {
            SendMessageW(edit, EM_SETSEL, 0, -1);
            return 0;
        }
        break;

    case WM_CHAR:
        if (wParam == VK_RETURN || wParam == 1)
        {
            return 0;
        }
        break;

    case WM_NCDESTROY:
        RemoveWindowSubclass(edit, SearchEditProc, subclassId);
        break;

    default:
        break;
    }

    return DefSubclassProc(edit, message, wParam, lParam);
}

void OpenSelectedSearchResult()
{
    const int selectedIndex = static_cast<int>(SendMessageW(g_searchResults, LB_GETCURSEL, 0, 0));
    const std::wstring query = GetWindowTextString(g_searchEdit);

    if (selectedIndex >= 0 &&
        selectedIndex < static_cast<int>(g_searchResultPositions.size()) &&
        selectedIndex < static_cast<int>(g_searchResultLengths.size()) &&
        !query.empty())
    {
        SelectTextViewerRange(
            g_searchResultPositions[static_cast<size_t>(selectedIndex)],
            g_searchResultLengths[static_cast<size_t>(selectedIndex)]);
    }
}

void SaveCurrentSearchState()
{
    if (g_currentLogPath.empty() || g_searchEdit == nullptr)
    {
        return;
    }

    SearchState state{};
    state.query = GetWindowTextString(g_searchEdit);
    state.selectedResultIndex = static_cast<int>(SendMessageW(g_searchResults, LB_GETCURSEL, 0, 0));
    state.regexEnabled = IsSearchRegexEnabled();
    g_searchStatesByPath[g_currentLogPath] = state;
}

void RestoreSearchStateForPath(const std::wstring& path)
{
    ClearSearchResults();
    SetWindowTextW(g_searchEdit, L"");
    if (g_searchRegexCheckbox != nullptr)
    {
        SendMessageW(g_searchRegexCheckbox, BM_SETCHECK, BST_UNCHECKED, 0);
    }

    const auto state = g_searchStatesByPath.find(path);
    if (state == g_searchStatesByPath.end())
    {
        return;
    }

    SetWindowTextW(g_searchEdit, state->second.query.c_str());
    if (g_searchRegexCheckbox != nullptr)
    {
        SendMessageW(g_searchRegexCheckbox, BM_SETCHECK, state->second.regexEnabled ? BST_CHECKED : BST_UNCHECKED, 0);
    }

    if (state->second.query.empty())
    {
        return;
    }

    RunSearch();

    const int selectedIndex = state->second.selectedResultIndex;
    if (selectedIndex >= 0 && selectedIndex < static_cast<int>(g_searchResultPositions.size()))
    {
        SendMessageW(g_searchResults, LB_SETCURSEL, selectedIndex, 0);
        OpenSelectedSearchResult();
    }
}

bool LoadTextFileIntoViewer(HWND window, const wchar_t* path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
    {
        MessageBoxW(window, L"Could not open the selected file.", kWindowTitle, MB_ICONERROR | MB_OK);
        return false;
    }

    std::vector<char> bytes(
        (std::istreambuf_iterator<char>(file)),
        std::istreambuf_iterator<char>());

    std::wstring text = ConvertTextToWideString(bytes);
    SaveCurrentSearchState();

    g_currentLogText = text;
    g_currentLogPath = path;
    SetWindowTextW(g_textViewer, text.c_str());
    RECT headerRect = GetMainPanelHeaderRect(window);
    InvalidateRect(window, &headerRect, FALSE);
    RestoreSearchStateForPath(g_currentLogPath);
    return true;
}

void AddOpenedFileToTree(const std::wstring& path)
{
    if (g_fileTree == nullptr || !IsSupportedLogFile(path))
    {
        return;
    }

    if (g_openedFilesRoot == nullptr)
    {
        g_openedFilesRoot = InsertTreeItem(g_fileTree, nullptr, L"Opened Files", nullptr);
    }

    InsertGroupedLogFile(g_fileTree, g_openedFilesRoot, path);
    TreeView_Expand(g_fileTree, g_openedFilesRoot, TVE_EXPAND);
}

void ShowOpenFileDialog(HWND window)
{
    wchar_t filePath[MAX_PATH]{};
    const std::wstring initialDirectory = ReadLastOpenDirectory();

    OPENFILENAMEW openFileName{};
    openFileName.lStructSize = sizeof(openFileName);
    openFileName.hwndOwner = window;
    openFileName.lpstrFilter = L"Text and log files (*.txt;*.log)\0*.txt;*.log\0All files (*.*)\0*.*\0";
    openFileName.lpstrFile = filePath;
    openFileName.nMaxFile = MAX_PATH;
    openFileName.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    openFileName.lpstrDefExt = L"txt";
    openFileName.lpstrInitialDir = initialDirectory.empty() ? nullptr : initialDirectory.c_str();

    if (GetOpenFileNameW(&openFileName))
    {
        if (LoadTextFileIntoViewer(window, filePath))
        {
            WriteLastOpenDirectory(GetParentDirectory(filePath));
            ResetFileTree();
            AddOpenedFileToTree(filePath);
        }
    }
}

bool AddFolderToTree(HWND tree, HTREEITEM parent, const std::wstring& folderPath)
{
    WIN32_FIND_DATAW findData{};
    HANDLE findHandle = FindFirstFileW(JoinPath(folderPath, L"*").c_str(), &findData);
    if (findHandle == INVALID_HANDLE_VALUE)
    {
        return false;
    }

    bool hasLogFiles = false;
    HTREEITEM folderItem = InsertTreeItem(tree, parent, GetFileNameFromPath(folderPath), nullptr);

    do
    {
        const std::wstring name = findData.cFileName;
        if (name == L"." || name == L"..")
        {
            continue;
        }

        const std::wstring path = JoinPath(folderPath, name);
        if ((findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
        {
            hasLogFiles = AddFolderToTree(tree, folderItem, path) || hasLogFiles;
        }
        else if (IsSupportedLogFile(path))
        {
            InsertGroupedLogFile(tree, folderItem, path);
            hasLogFiles = true;
        }
    } while (FindNextFileW(findHandle, &findData));

    FindClose(findHandle);

    if (!hasLogFiles)
    {
        TreeView_DeleteItem(tree, folderItem);
        return false;
    }

    TreeView_Expand(tree, folderItem, TVE_EXPAND);
    return true;
}

int CALLBACK OpenFolderDialogCallback(HWND dialog, UINT message, LPARAM, LPARAM data)
{
    if (message == BFFM_INITIALIZED && data != 0)
    {
        SendMessageW(dialog, BFFM_SETSELECTIONW, TRUE, data);
    }

    return 0;
}

void ShowOpenFolderDialog(HWND window)
{
    wchar_t folderPath[MAX_PATH]{};
    const std::wstring initialDirectory = ReadLastOpenDirectory();

    BROWSEINFOW browseInfo{};
    browseInfo.hwndOwner = window;
    browseInfo.lpszTitle = L"Open a folder containing log files";
    browseInfo.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    browseInfo.lpfn = OpenFolderDialogCallback;
    browseInfo.lParam = reinterpret_cast<LPARAM>(
        initialDirectory.empty() ? nullptr : initialDirectory.c_str());

    PIDLIST_ABSOLUTE selectedFolder = SHBrowseForFolderW(&browseInfo);
    if (selectedFolder == nullptr)
    {
        return;
    }

    const bool gotPath = SHGetPathFromIDListW(selectedFolder, folderPath) == TRUE;
    CoTaskMemFree(selectedFolder);

    if (!gotPath)
    {
        MessageBoxW(window, L"Could not read the selected folder path.", kWindowTitle, MB_ICONERROR | MB_OK);
        return;
    }

    WriteLastOpenDirectory(folderPath);

    ResetFileTree();

    if (!AddFolderToTree(g_fileTree, nullptr, folderPath))
    {
        InsertPlaceholderTreeItem(g_fileTree, L"No .log or .txt files found");
    }
}

std::wstring EnsureZipExtension(const std::wstring& path)
{
    if (GetFileExtension(path) == L".zip")
    {
        return path;
    }

    return path + L".zip";
}

void ShowZipFilesDialog(HWND window, const std::vector<std::wstring>& selectedPaths, const wchar_t* emptySelectionMessage)
{
    if (selectedPaths.empty())
    {
        MessageBoxW(window, emptySelectionMessage, kWindowTitle, MB_ICONINFORMATION | MB_OK);
        return;
    }

    std::vector<ZipEntry> entries;
    if (!PrepareZipEntries(window, selectedPaths, entries))
    {
        return;
    }

    wchar_t archivePath[MAX_PATH] = L"logs.zip";
    OPENFILENAMEW saveFileName{};
    saveFileName.lStructSize = sizeof(saveFileName);
    saveFileName.hwndOwner = window;
    saveFileName.lpstrFilter = L"Zip archives (*.zip)\0*.zip\0All files (*.*)\0*.*\0";
    saveFileName.lpstrFile = archivePath;
    saveFileName.nMaxFile = MAX_PATH;
    saveFileName.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    saveFileName.lpstrDefExt = L"zip";

    if (!GetSaveFileNameW(&saveFileName))
    {
        return;
    }

    const std::wstring destinationPath = EnsureZipExtension(archivePath);
    if (!WriteZipArchive(destinationPath, entries))
    {
        MessageBoxW(window, L"Could not create the zip archive.", kWindowTitle, MB_ICONERROR | MB_OK);
        return;
    }

    const std::wstring message = L"Created zip archive with " +
        std::to_wstring(entries.size()) +
        (entries.size() == 1 ? L" file." : L" files.");
    MessageBoxW(window, message.c_str(), kWindowTitle, MB_ICONINFORMATION | MB_OK);
}

void ShowZipCheckedFilesDialog(HWND window)
{
    std::vector<std::wstring> selectedPaths;
    CollectCheckedFilePaths(g_fileTree, TreeView_GetRoot(g_fileTree), selectedPaths);
    ShowZipFilesDialog(
        window,
        selectedPaths,
        L"Check one or more log files, groups, or folders before creating a zip archive.");
}

void ShowZipTreeSelectionDialog(HWND window, HTREEITEM selectedItem)
{
    std::vector<std::wstring> selectedPaths;
    CollectTreeItemFilePaths(g_fileTree, selectedItem, selectedPaths);
    ShowZipFilesDialog(
        window,
        selectedPaths,
        L"Right-click a log file, group, or folder before creating a zip archive.");
}

void LayoutTextViewer(HWND window, bool redraw)
{
    if (g_textViewer == nullptr)
    {
        return;
    }

    RECT textViewerRect = GetTextViewerRect(window);
    SetWindowPos(
        g_textViewer,
        nullptr,
        textViewerRect.left,
        textViewerRect.top,
        textViewerRect.right - textViewerRect.left,
        textViewerRect.bottom - textViewerRect.top,
        SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS | (redraw ? 0 : SWP_NOREDRAW));
}

void LayoutSearchControls(HWND window, bool redraw)
{
    if (g_searchEdit == nullptr || g_searchRegexCheckbox == nullptr || g_searchButton == nullptr || g_searchResults == nullptr)
    {
        return;
    }

    RECT searchEditRect = GetSearchEditRect(window);
    RECT searchRegexCheckboxRect = GetSearchRegexCheckboxRect(window);
    RECT searchButtonRect = GetSearchButtonRect(window);
    RECT searchResultsRect = GetSearchResultsRect(window);
    const UINT flags = SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS | (redraw ? 0 : SWP_NOREDRAW);

    SetWindowPos(
        g_searchEdit,
        nullptr,
        searchEditRect.left,
        searchEditRect.top,
        searchEditRect.right - searchEditRect.left,
        searchEditRect.bottom - searchEditRect.top,
        flags);

    SetWindowPos(
        g_searchRegexCheckbox,
        nullptr,
        searchRegexCheckboxRect.left,
        searchRegexCheckboxRect.top,
        searchRegexCheckboxRect.right - searchRegexCheckboxRect.left,
        searchRegexCheckboxRect.bottom - searchRegexCheckboxRect.top,
        flags);

    SetWindowPos(
        g_searchButton,
        nullptr,
        searchButtonRect.left,
        searchButtonRect.top,
        searchButtonRect.right - searchButtonRect.left,
        searchButtonRect.bottom - searchButtonRect.top,
        flags);

    SetWindowPos(
        g_searchResults,
        nullptr,
        searchResultsRect.left,
        searchResultsRect.top,
        searchResultsRect.right - searchResultsRect.left,
        searchResultsRect.bottom - searchResultsRect.top,
        flags);
}

void LayoutFileTree(HWND window, bool redraw)
{
    if (g_fileTree == nullptr)
    {
        return;
    }

    RECT fileTreeRect = GetFileTreeRect(window);
    SetWindowPos(
        g_fileTree,
        nullptr,
        fileTreeRect.left,
        fileTreeRect.top,
        fileTreeRect.right - fileTreeRect.left,
        fileTreeRect.bottom - fileTreeRect.top,
        SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS | (redraw ? 0 : SWP_NOREDRAW));
}

void LayoutChildWindows(HWND window, bool redraw)
{
    LayoutFileTree(window, redraw);
    LayoutSearchControls(window, redraw);
    LayoutTextViewer(window, redraw);
}

void HandleFileTreeStateImageClick()
{
    const DWORD messagePosition = GetMessagePos();
    POINT screenPoint{
        GET_X_LPARAM(messagePosition),
        GET_Y_LPARAM(messagePosition)};
    POINT treePoint = screenPoint;
    ScreenToClient(g_fileTree, &treePoint);

    TVHITTESTINFO hitTest{};
    hitTest.pt = treePoint;
    HTREEITEM item = TreeView_HitTest(g_fileTree, &hitTest);

    if (item != nullptr && (hitTest.flags & TVHT_ONITEMSTATEICON) != 0)
    {
        ToggleTreeItemChecked(g_fileTree, item);
    }
}

void ShowFileTreeContextMenu(HWND window, LPARAM lParam)
{
    POINT screenPoint{};
    HTREEITEM item = nullptr;

    if (lParam == -1)
    {
        item = TreeView_GetSelection(g_fileTree);
        if (item == nullptr)
        {
            return;
        }

        RECT itemRect{};
        if (!TreeView_GetItemRect(g_fileTree, item, &itemRect, TRUE))
        {
            return;
        }

        screenPoint.x = itemRect.left;
        screenPoint.y = itemRect.bottom;
        ClientToScreen(g_fileTree, &screenPoint);
    }
    else
    {
        screenPoint.x = GET_X_LPARAM(lParam);
        screenPoint.y = GET_Y_LPARAM(lParam);

        POINT treePoint = screenPoint;
        ScreenToClient(g_fileTree, &treePoint);

        TVHITTESTINFO hitTest{};
        hitTest.pt = treePoint;
        item = TreeView_HitTest(g_fileTree, &hitTest);
        if (item == nullptr)
        {
            return;
        }

        TreeView_SelectItem(g_fileTree, item);
    }

    std::vector<std::wstring> selectedPaths;
    CollectTreeItemFilePaths(g_fileTree, item, selectedPaths);
    if (selectedPaths.empty())
    {
        return;
    }

    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, kZipTreeSelectionMenuId, L"Zip Selection with Compression...");

    const int command = TrackPopupMenu(
        menu,
        TPM_RIGHTBUTTON | TPM_RETURNCMD,
        screenPoint.x,
        screenPoint.y,
        0,
        window,
        nullptr);

    DestroyMenu(menu);

    if (command == kZipTreeSelectionMenuId)
    {
        ShowZipTreeSelectionDialog(window, item);
    }
}

void CreateAppMenu(HWND window)
{
    HMENU menu = CreateMenu();
    HMENU fileMenu = CreatePopupMenu();
    HMENU viewMenu = CreatePopupMenu();

    AppendMenuW(fileMenu, MF_STRING, kOpenFileMenuId, L"&Open...");
    AppendMenuW(fileMenu, MF_STRING, kOpenFolderMenuId, L"Open &Folder...");
    AppendMenuW(fileMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(fileMenu, MF_STRING, kZipCheckedFilesMenuId, L"&Zip Checked Files...");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(fileMenu), L"&File");
    AppendMenuW(viewMenu, MF_STRING | (g_wordWrap ? MF_CHECKED : MF_UNCHECKED), kWordWrapMenuId, L"&Word Wrap");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(viewMenu), L"&View");

    SetMenu(window, menu);
}

void AddTreeStateImage(HIMAGELIST imageList, bool drawBox, bool checked)
{
    HDC screenDc = GetDC(nullptr);
    HDC memoryDc = CreateCompatibleDC(screenDc);
    HBITMAP bitmap = CreateCompatibleBitmap(screenDc, kTreeStateImageSize, kTreeStateImageSize);
    HGDIOBJ oldBitmap = SelectObject(memoryDc, bitmap);

    RECT rect{0, 0, kTreeStateImageSize, kTreeStateImageSize};
    // The magenta fill is masked out when the image enters the state image list.
    HBRUSH backgroundBrush = CreateSolidBrush(kTreeStateImageMaskColor);
    FillRect(memoryDc, &rect, backgroundBrush);
    DeleteObject(backgroundBrush);

    if (drawBox)
    {
        RECT checkboxRect{
            kTreeCheckboxInset,
            kTreeCheckboxInset,
            kTreeCheckboxRight,
            kTreeCheckboxBottom};
        DrawFrameControl(
            memoryDc,
            &checkboxRect,
            DFC_BUTTON,
            DFCS_BUTTONCHECK | (checked ? DFCS_CHECKED : 0));
    }

    SelectObject(memoryDc, oldBitmap);
    ImageList_AddMasked(imageList, bitmap, kTreeStateImageMaskColor);

    DeleteObject(bitmap);
    DeleteDC(memoryDc);
    ReleaseDC(nullptr, screenDc);
}

void CreateFileTreeStateImages()
{
    if (g_fileTreeStateImages != nullptr)
    {
        ImageList_Destroy(g_fileTreeStateImages);
        g_fileTreeStateImages = nullptr;
    }

    g_fileTreeStateImages = ImageList_Create(
        kTreeStateImageSize,
        kTreeStateImageSize,
        ILC_COLOR24 | ILC_MASK,
        kTreeStateImageCount,
        0);
    AddTreeStateImage(g_fileTreeStateImages, false, false);
    AddTreeStateImage(g_fileTreeStateImages, true, false);
    AddTreeStateImage(g_fileTreeStateImages, true, true);
    TreeView_SetImageList(g_fileTree, g_fileTreeStateImages, TVSIL_STATE);
}

void CreateFileTree(HWND window)
{
    g_fileTree = CreateWindowExW(
        WS_EX_CLIENTEDGE,
        WC_TREEVIEWW,
        L"",
        WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | TVS_HASLINES | TVS_HASBUTTONS |
            TVS_LINESATROOT | TVS_SHOWSELALWAYS,
        0,
        0,
        0,
        0,
        window,
        nullptr,
        reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(window, GWLP_HINSTANCE)),
        nullptr);

    SendMessageW(g_fileTree, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
    CreateFileTreeStateImages();
    InsertPlaceholderTreeItem(g_fileTree, L"Open a log file or folder");
}

void CreateTextViewer(HWND window)
{
    DWORD style = WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_VSCROLL |
        ES_LEFT | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY;

    if (!g_wordWrap)
    {
        style |= WS_HSCROLL | ES_AUTOHSCROLL;
    }

    g_textViewer = CreateWindowExW(
        WS_EX_CLIENTEDGE,
        L"EDIT",
        L"Open a .txt or .log file from File > Open...",
        style,
        0,
        0,
        0,
        0,
        window,
        nullptr,
        reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(window, GWLP_HINSTANCE)),
        nullptr);

    SendMessageW(g_textViewer, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
    LayoutTextViewer(window, true);
}

void UpdateWordWrapMenu(HWND window)
{
    HMENU menu = GetMenu(window);
    if (menu == nullptr)
    {
        return;
    }

    CheckMenuItem(menu, kWordWrapMenuId, MF_BYCOMMAND | (g_wordWrap ? MF_CHECKED : MF_UNCHECKED));
    DrawMenuBar(window);
}

void RecreateTextViewer(HWND window)
{
    const bool hadFocus = GetFocus() == g_textViewer;
    DWORD selectionStart = 0;
    DWORD selectionEnd = 0;

    if (g_textViewer != nullptr)
    {
        SendMessageW(g_textViewer, EM_GETSEL, reinterpret_cast<WPARAM>(&selectionStart), reinterpret_cast<LPARAM>(&selectionEnd));
        DestroyWindow(g_textViewer);
        g_textViewer = nullptr;
    }

    CreateTextViewer(window);

    if (!g_currentLogText.empty())
    {
        SetWindowTextW(g_textViewer, g_currentLogText.c_str());
        SendMessageW(g_textViewer, EM_SETSEL, selectionStart, selectionEnd);
        SendMessageW(g_textViewer, EM_SCROLLCARET, 0, 0);
    }

    if (hadFocus)
    {
        SetFocus(g_textViewer);
    }
}

void ToggleWordWrap(HWND window)
{
    g_wordWrap = !g_wordWrap;
    WriteWordWrapSetting(g_wordWrap);
    UpdateWordWrapMenu(window);
    RecreateTextViewer(window);
}

void CreateSearchControls(HWND window)
{
    HINSTANCE instance = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(window, GWLP_HINSTANCE));

    g_searchEdit = CreateWindowExW(
        WS_EX_CLIENTEDGE,
        L"EDIT",
        L"",
        WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | ES_AUTOHSCROLL,
        0,
        0,
        0,
        0,
        window,
        reinterpret_cast<HMENU>(kSearchEditId),
        instance,
        nullptr);

    g_searchButton = CreateWindowExW(
        0,
        L"BUTTON",
        L"Find",
        WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | BS_PUSHBUTTON,
        0,
        0,
        0,
        0,
        window,
        reinterpret_cast<HMENU>(kSearchButtonId),
        instance,
        nullptr);

    g_searchRegexCheckbox = CreateWindowExW(
        0,
        L"BUTTON",
        L"Regex",
        WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | BS_AUTOCHECKBOX,
        0,
        0,
        0,
        0,
        window,
        reinterpret_cast<HMENU>(kSearchRegexCheckboxId),
        instance,
        nullptr);

    g_searchResults = CreateWindowExW(
        WS_EX_CLIENTEDGE,
        L"LISTBOX",
        L"",
        WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_VSCROLL |
            LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
        0,
        0,
        0,
        0,
        window,
        reinterpret_cast<HMENU>(kSearchResultsId),
        instance,
        nullptr);

    HFONT font = reinterpret_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    SendMessageW(g_searchEdit, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    SendMessageW(g_searchRegexCheckbox, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    SendMessageW(g_searchButton, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    SendMessageW(g_searchResults, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    SetWindowSubclass(g_searchEdit, SearchEditProc, kSearchEditSubclassId, 0);
}

void PaintMainWindow(HWND window, HDC deviceContext)
{
    // Split the client area into the panel, splitter, and main content.
    RECT sidePanelRect = GetSidePanelRect(window);
    RECT splitterRect = GetSplitterRect(window);
    RECT contentRect = GetContentRect(window);
    RECT mainPanelRect = GetMainPanelRect(window);

    HBRUSH sidePanelBrush = CreateSolidBrush(RGB(245, 247, 250));
    HBRUSH splitterBrush = CreateSolidBrush(RGB(160, 166, 176));
    HBRUSH contentBrush = CreateSolidBrush(RGB(255, 255, 255));
    HBRUSH mainPanelBrush = CreateSolidBrush(RGB(250, 251, 252));

    FillRect(deviceContext, &sidePanelRect, sidePanelBrush);
    FillRect(deviceContext, &splitterRect, splitterBrush);
    FillRect(deviceContext, &contentRect, contentBrush);
    FillRect(deviceContext, &mainPanelRect, mainPanelBrush);
    FrameRect(deviceContext, &mainPanelRect, reinterpret_cast<HBRUSH>(GetStockObject(GRAY_BRUSH)));

    // GDI objects created with CreateSolidBrush must be released.
    DeleteObject(sidePanelBrush);
    DeleteObject(splitterBrush);
    DeleteObject(contentBrush);
    DeleteObject(mainPanelBrush);

    SetBkMode(deviceContext, TRANSPARENT);
    SetTextColor(deviceContext, RGB(35, 39, 47));

    RECT sidePanelTextRect = sidePanelRect;
    sidePanelTextRect.left += 16;
    sidePanelTextRect.top += 16;
    DrawTextW(
        deviceContext,
        L"Log Files",
        -1,
        &sidePanelTextRect,
        DT_LEFT | DT_TOP | DT_SINGLELINE);

    const std::wstring mainPanelTitle = g_currentLogPath.empty()
        ? L"No log file open"
        : GetFileNameFromPath(g_currentLogPath);

    RECT mainPanelHeaderRect = GetMainPanelHeaderRect(window);
    DrawTextW(
        deviceContext,
        mainPanelTitle.c_str(),
        -1,
        &mainPanelHeaderRect,
        DT_LEFT | DT_TOP | DT_SINGLELINE);

    RECT searchLabelRect = mainPanelRect;
    searchLabelRect.left += 12;
    searchLabelRect.top = mainPanelRect.bottom - kSearchResultsHeight - kSearchRowHeight + 11;
    DrawTextW(
        deviceContext,
        L"Search",
        -1,
        &searchLabelRect,
        DT_LEFT | DT_TOP | DT_SINGLELINE);
}

LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_CREATE:
        g_wordWrap = ReadWordWrapSetting();
        CreateAppMenu(window);
        CreateFileTree(window);
        CreateSearchControls(window);
        CreateTextViewer(window);
        LayoutChildWindows(window, true);
        return 0;

    case WM_PAINT:
    {
        // Paint is handled inside BeginPaint/EndPaint as required by Win32.
        PAINTSTRUCT paint;
        HDC deviceContext = BeginPaint(window, &paint);

        PaintMainWindow(window, deviceContext);

        EndPaint(window, &paint);
        return 0;
    }

    case WM_ERASEBKGND:
        // The paint handler fills the full client area, so skip white erase flicker.
        return 1;

    case WM_SIZE:
        // Re-clamp the panel when the window changes size.
        g_sidePanelWidth = ClampSidePanelWidth(window, g_sidePanelWidth);
        LayoutChildWindows(window, true);
        InvalidateRect(window, nullptr, FALSE);
        return 0;

    case WM_COMMAND:
        switch (LOWORD(wParam))
        {
        case kOpenFileMenuId:
            ShowOpenFileDialog(window);
            return 0;

        case kOpenFolderMenuId:
            ShowOpenFolderDialog(window);
            return 0;

        case kZipCheckedFilesMenuId:
            ShowZipCheckedFilesDialog(window);
            return 0;

        case kWordWrapMenuId:
            ToggleWordWrap(window);
            return 0;

        case kSearchButtonId:
            RunSearch();
            return 0;

        case kSearchResultsId:
            if (HIWORD(wParam) == LBN_SELCHANGE)
            {
                OpenSelectedSearchResult();
                return 0;
            }
            break;

        default:
            break;
        }
        break;

    case WM_NOTIFY:
    {
        const NMHDR* notification = reinterpret_cast<const NMHDR*>(lParam);
        if (notification->hwndFrom == g_fileTree && notification->code == NM_CLICK)
        {
            HandleFileTreeStateImageClick();
            return 0;
        }

        if (notification->hwndFrom == g_fileTree && notification->code == TVN_KEYDOWN)
        {
            const NMTVKEYDOWN* keyDown = reinterpret_cast<const NMTVKEYDOWN*>(lParam);
            if (keyDown->wVKey == VK_SPACE)
            {
                ToggleTreeItemChecked(g_fileTree, TreeView_GetSelection(g_fileTree));
                return 0;
            }
        }

        if (notification->hwndFrom == g_fileTree &&
            (notification->code == TVN_SELCHANGEDW || notification->code == NM_DBLCLK))
        {
            HTREEITEM selectedItem = TreeView_GetSelection(g_fileTree);
            const std::wstring* path = GetTreeItemPath(g_fileTree, selectedItem);
            if (path != nullptr)
            {
                LoadTextFileIntoViewer(window, path->c_str());
                return 0;
            }
        }
        break;
    }

    case WM_CONTEXTMENU:
        if (reinterpret_cast<HWND>(wParam) == g_fileTree)
        {
            ShowFileTreeContextMenu(window, lParam);
            return 0;
        }
        break;

    case WM_LBUTTONDOWN:
    {
        POINT mousePosition{
            GET_X_LPARAM(lParam),
            GET_Y_LPARAM(lParam)};

        // Start resizing when the user presses on the splitter.
        if (IsPointInsideRect(GetSplitterRect(window), mousePosition))
        {
            g_isResizingSidePanel = true;
            SetCapture(window);
            SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
            return 0;
        }

        break;
    }

    case WM_MOUSEMOVE:
    {
        POINT mousePosition{
            GET_X_LPARAM(lParam),
            GET_Y_LPARAM(lParam)};

        if (g_isResizingSidePanel)
        {
            // Mouse capture lets resizing continue outside the window.
            const int oldSidePanelWidth = g_sidePanelWidth;
            const int newSidePanelWidth = ClampSidePanelWidth(window, mousePosition.x);

            if (newSidePanelWidth != oldSidePanelWidth)
            {
                RECT dirtyRect = GetResizeDirtyRect(window, oldSidePanelWidth, newSidePanelWidth);
                g_sidePanelWidth = newSidePanelWidth;
                LayoutChildWindows(window, true);
                RedrawWindow(window, &dirtyRect, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
            }

            return 0;
        }

        if (IsPointInsideRect(GetSplitterRect(window), mousePosition))
        {
            SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
            return 0;
        }

        break;
    }

    case WM_LBUTTONUP:
        if (g_isResizingSidePanel)
        {
            // Finish the drag and return mouse handling to the system.
            g_isResizingSidePanel = false;
            LayoutChildWindows(window, true);
            ReleaseCapture();
            return 0;
        }
        break;

    case WM_CAPTURECHANGED:
        if (g_isResizingSidePanel)
        {
            g_isResizingSidePanel = false;
            LayoutChildWindows(window, true);
            InvalidateRect(window, nullptr, FALSE);
        }
        break;

    case WM_DESTROY:
        if (g_fileTreeStateImages != nullptr)
        {
            ImageList_Destroy(g_fileTreeStateImages);
            g_fileTreeStateImages = nullptr;
        }
        PostQuitMessage(0);
        return 0;

    default:
        return DefWindowProcW(window, message, wParam, lParam);
    }

    return DefWindowProcW(window, message, wParam, lParam);
}

bool RegisterMainWindowClass(HINSTANCE instance)
{
    // Register the window class before creating any windows of this type.
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = 0;
    windowClass.lpfnWndProc = WindowProc;
    windowClass.hInstance = instance;
    windowClass.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    windowClass.lpszClassName = kWindowClassName;
    windowClass.hIconSm = LoadIconW(nullptr, IDI_APPLICATION);

    return RegisterClassExW(&windowClass) != 0;
}

HWND CreateMainWindow(HINSTANCE instance, int showCommand)
{
    // Create the top-level application window.
    HWND window = CreateWindowExW(
        0,
        kWindowClassName,
        kWindowTitle,
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        900,
        600,
        nullptr,
        nullptr,
        instance,
        nullptr);

    if (window != nullptr)
    {
        ShowWindow(window, showCommand);
        UpdateWindow(window);
    }

    return window;
}
}

#ifndef SPORA_UNIT_TESTS
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand)
{
    // A Win32 app starts by registering a class, creating a window, then
    // running the message loop until WM_QUIT is posted.
    INITCOMMONCONTROLSEX commonControls{};
    commonControls.dwSize = sizeof(commonControls);
    commonControls.dwICC = ICC_TREEVIEW_CLASSES;
    InitCommonControlsEx(&commonControls);

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    if (!RegisterMainWindowClass(instance))
    {
        MessageBoxW(nullptr, L"Window registration failed.", kWindowTitle, MB_ICONERROR | MB_OK);
        CoUninitialize();
        return 1;
    }

    if (CreateMainWindow(instance, showCommand) == nullptr)
    {
        MessageBoxW(nullptr, L"Window creation failed.", kWindowTitle, MB_ICONERROR | MB_OK);
        CoUninitialize();
        return 1;
    }

    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0)
    {
        // Translate keyboard input and dispatch each message to WindowProc.
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    CoUninitialize();
    return static_cast<int>(message.wParam);
}
#endif
