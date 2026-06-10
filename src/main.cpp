#include <windows.h>
#include <windowsx.h>
#include <commdlg.h>
#include <commctrl.h>
#include <shlobj.h>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{
constexpr wchar_t kWindowClassName[] = L"SporaWindowClass";
constexpr wchar_t kWindowTitle[] = L"Spora";
constexpr int kOpenFileMenuId = 1001;
constexpr int kOpenFolderMenuId = 1002;
constexpr int kSearchEditId = 2001;
constexpr int kSearchButtonId = 2002;
constexpr int kSearchResultsId = 2003;
constexpr int kInitialSidePanelWidth = 240;
constexpr int kMinimumSidePanelWidth = 120;
constexpr int kMinimumContentWidth = 220;
constexpr int kSplitterWidth = 6;
constexpr int kMainPanelPadding = 12;
constexpr int kMainPanelHeaderHeight = 40;
constexpr int kSearchControlHeight = 24;
constexpr int kSearchButtonWidth = 72;
constexpr int kSearchResultsHeight = 150;
constexpr int kSearchRowHeight = 40;
constexpr int kSidePanelPadding = 12;
constexpr int kSidePanelHeaderHeight = 42;
constexpr wchar_t kSettingsSection[] = L"Dialogs";
constexpr wchar_t kLastOpenDirectoryKey[] = L"LastOpenDirectory";

// Simple UI state for the resizable left panel.
int g_sidePanelWidth = kInitialSidePanelWidth;
bool g_isResizingSidePanel = false;
HWND g_textViewer = nullptr;
HWND g_searchEdit = nullptr;
HWND g_searchButton = nullptr;
HWND g_searchResults = nullptr;
HWND g_fileTree = nullptr;
HTREEITEM g_openedFilesRoot = nullptr;
std::wstring g_currentLogText;
std::wstring g_currentLogPath;
std::vector<int> g_searchResultPositions;
std::vector<std::unique_ptr<std::wstring>> g_treeFilePaths;

struct SearchState
{
    std::wstring query;
    int selectedResultIndex = -1;
};

std::unordered_map<std::wstring, SearchState> g_searchStatesByPath;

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

RECT GetSearchEditRect(HWND window)
{
    RECT mainPanelRect = GetMainPanelRect(window);
    const int buttonRight = mainPanelRect.right - 12;
    const int buttonLeft = buttonRight - kSearchButtonWidth;
    const int editLeft = mainPanelRect.left + 72;
    const int editRight = buttonLeft - 6;
    const int searchTop = mainPanelRect.bottom - kSearchResultsHeight - kSearchRowHeight;
    const int controlTop = searchTop + 8;

    return RECT{
        editLeft,
        controlTop,
        editRight > editLeft ? editRight : editLeft,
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

std::wstring* StoreTreeFilePath(const std::wstring& path)
{
    g_treeFilePaths.push_back(std::make_unique<std::wstring>(path));
    return g_treeFilePaths.back().get();
}

HTREEITEM InsertTreeItem(HWND tree, HTREEITEM parent, const std::wstring& label, std::wstring* filePath)
{
    TVINSERTSTRUCTW insert{};
    insert.hParent = parent;
    insert.hInsertAfter = TVI_LAST;
    insert.item.mask = TVIF_TEXT | TVIF_PARAM;
    insert.item.pszText = const_cast<wchar_t*>(label.c_str());
    insert.item.lParam = reinterpret_cast<LPARAM>(filePath);

    return TreeView_InsertItem(tree, &insert);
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
        TVITEMW treeItem{};
        treeItem.mask = TVIF_PARAM;
        treeItem.hItem = child;

        if (TreeView_GetItem(tree, &treeItem) &&
            treeItem.lParam == 0 &&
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

void RunSearch()
{
    ClearSearchResults();

    const std::wstring query = GetWindowTextString(g_searchEdit);
    if (query.empty() || g_currentLogText.empty())
    {
        return;
    }

    const std::wstring lowerText = ToLower(g_currentLogText);
    const std::wstring lowerQuery = ToLower(query);
    size_t lineStart = 0;
    int lineNumber = 1;

    while (lineStart < g_currentLogText.size())
    {
        size_t lineEnd = g_currentLogText.find(L'\n', lineStart);
        if (lineEnd == std::wstring::npos)
        {
            lineEnd = g_currentLogText.size();
        }

        const std::wstring lowerLine = lowerText.substr(lineStart, lineEnd - lineStart);
        const size_t matchOffset = lowerLine.find(lowerQuery);
        if (matchOffset != std::wstring::npos)
        {
            std::wstring line = g_currentLogText.substr(lineStart, lineEnd - lineStart);
            if (!line.empty() && line.back() == L'\r')
            {
                line.pop_back();
            }

            const std::wstring itemText = L"Line " + std::to_wstring(lineNumber) + L": " + line;
            const int itemIndex = static_cast<int>(
                SendMessageW(g_searchResults, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(itemText.c_str())));

            if (itemIndex >= 0)
            {
                g_searchResultPositions.push_back(static_cast<int>(lineStart + matchOffset));
            }
        }

        lineStart = lineEnd + 1;
        ++lineNumber;
    }

    if (g_searchResultPositions.empty())
    {
        SendMessageW(g_searchResults, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"No matches found"));
        return;
    }

    SendMessageW(g_searchResults, LB_SETCURSEL, 0, 0);
    SelectTextViewerRange(g_searchResultPositions.front(), static_cast<int>(query.size()));
    SetFocus(g_searchEdit);
}

void OpenSelectedSearchResult()
{
    const int selectedIndex = static_cast<int>(SendMessageW(g_searchResults, LB_GETCURSEL, 0, 0));
    const std::wstring query = GetWindowTextString(g_searchEdit);

    if (selectedIndex >= 0 &&
        selectedIndex < static_cast<int>(g_searchResultPositions.size()) &&
        !query.empty())
    {
        SelectTextViewerRange(g_searchResultPositions[static_cast<size_t>(selectedIndex)], static_cast<int>(query.size()));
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
    g_searchStatesByPath[g_currentLogPath] = state;
}

void RestoreSearchStateForPath(const std::wstring& path)
{
    ClearSearchResults();
    SetWindowTextW(g_searchEdit, L"");

    const auto state = g_searchStatesByPath.find(path);
    if (state == g_searchStatesByPath.end())
    {
        return;
    }

    SetWindowTextW(g_searchEdit, state->second.query.c_str());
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
            TreeView_DeleteAllItems(g_fileTree);
            g_treeFilePaths.clear();
            g_openedFilesRoot = nullptr;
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

    TreeView_DeleteAllItems(g_fileTree);
    g_treeFilePaths.clear();
    g_openedFilesRoot = nullptr;

    if (!AddFolderToTree(g_fileTree, nullptr, folderPath))
    {
        InsertTreeItem(g_fileTree, nullptr, L"No .log or .txt files found", nullptr);
    }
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
    if (g_searchEdit == nullptr || g_searchButton == nullptr || g_searchResults == nullptr)
    {
        return;
    }

    RECT searchEditRect = GetSearchEditRect(window);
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

void CreateAppMenu(HWND window)
{
    HMENU menu = CreateMenu();
    HMENU fileMenu = CreatePopupMenu();

    AppendMenuW(fileMenu, MF_STRING, kOpenFileMenuId, L"&Open...");
    AppendMenuW(fileMenu, MF_STRING, kOpenFolderMenuId, L"Open &Folder...");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(fileMenu), L"&File");

    SetMenu(window, menu);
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
    InsertTreeItem(g_fileTree, nullptr, L"Open a log file or folder", nullptr);
}

void CreateTextViewer(HWND window)
{
    g_textViewer = CreateWindowExW(
        WS_EX_CLIENTEDGE,
        L"EDIT",
        L"Open a .txt or .log file from File > Open...",
        WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_VSCROLL | WS_HSCROLL |
            ES_LEFT | ES_MULTILINE | ES_AUTOVSCROLL | ES_AUTOHSCROLL | ES_READONLY,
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
    SendMessageW(g_searchButton, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    SendMessageW(g_searchResults, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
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
        L"Side Panel",
        -1,
        &sidePanelTextRect,
        DT_LEFT | DT_TOP | DT_SINGLELINE);

    RECT mainPanelHeaderRect = mainPanelRect;
    mainPanelHeaderRect.left += 12;
    mainPanelHeaderRect.top += 8;
    DrawTextW(
        deviceContext,
        L"Main Panel",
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
        if (notification->hwndFrom == g_fileTree &&
            (notification->code == TVN_SELCHANGEDW || notification->code == NM_DBLCLK))
        {
            HTREEITEM selectedItem = TreeView_GetSelection(g_fileTree);
            TVITEMW item{};
            item.mask = TVIF_PARAM;
            item.hItem = selectedItem;

            if (selectedItem != nullptr && TreeView_GetItem(g_fileTree, &item))
            {
                const std::wstring* path = reinterpret_cast<const std::wstring*>(item.lParam);
                if (path != nullptr)
                {
                    LoadTextFileIntoViewer(window, path->c_str());
                    return 0;
                }
            }
        }
        break;
    }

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
