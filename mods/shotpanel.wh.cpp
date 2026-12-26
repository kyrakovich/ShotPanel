// ==WindhawkMod==
// @id              shotpanel
// @name            ShotPanel
// @description     Compact clipboard history for selecting and sharing ordered batches of screenshots. Russian interface.
// @description:ru  Панель Win+V с текстом и выбором нескольких скриншотов в нужном порядке.
// @version         2.0.0
// @author          kyrakovich
// @github          https://github.com/kyrakovich
// @homepage        https://github.com/kyrakovich/ShotPanel
// @include         explorer.exe
// @architecture    x86-64
// @compilerOptions -lole32 -luuid -lshell32 -lshlwapi -lshcore -lcomdlg32 -lgdi32 -luser32 -ldwmapi -ld2d1 -ldwrite -lwindowscodecs -lruntimeobject -lwindowsapp -lwtsapi32
// ==/WindhawkMod==

// ==WindhawkModReadme==
/*
# ShotPanel 2.0.0

Включите журнал буфера обмена Windows. Закройте ShotPanel 1.x и отключите его
автозапуск. После включения мода нажмите **Win + V**.

Нажмите на снимки в нужном порядке и выберите **Копировать**, затем вставьте
через **Ctrl + V**. Перетащите миниатюры в ленте для перестановки. Левый клик
по тексту копирует запись, правый клик открывает просмотр. **F5** обновляет
список. **Ctrl + Shift + F8** показывает панель без переназначения Win + V.

Мод хранит миниатюры в памяти. Для передачи файлов он создаёт временные PNG
в папке %LOCALAPPDATA%\ShotPanel\Temp и удаляет свои файлы старше суток при
следующей очистке. Записи не отправляются по сети. Для обычного Win + V
отключите переназначение в настройках мода.

Код и интерфейс сгенерированы ИИ (OpenAI Codex) по идее и отзывам пользователя.
*/
// ==/WindhawkModReadme==

// ==WindhawkModSettings==
/*
- replaceWinV: true
  $name: Use Win + V
  $name:ru: Открывать панель по Win + V
  $description: Ctrl + Shift + F8 remains available as a second shortcut.
  $description:ru: Ctrl + Shift + F8 работает и при отключённой замене.
- cacheMinutes: 5
  $name: Minutes to keep history in memory while hidden (0–30)
  $name:ru: Минуты хранения кэша после закрытия панели (0–30)
  $description: Set to 0 to clear the cache as soon as the panel closes.
  $description:ru: Установите 0 для очистки кэша сразу после закрытия.
*/
// ==/WindhawkModSettings==

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#undef min
#undef max
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.ApplicationModel.DataTransfer.h>
#include <winrt/Windows.Storage.Streams.h>
#include <shcore.h>
#include <shellscalingapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <wtsapi32.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <windowsx.h>
#include <map>
#include <optional>
#include <span>
#include <thread>
#include <functional>
#include <cwctype>
#include <cstring>
#include <unordered_map>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace shotpanel {
using namespace std::chrono_literals;
namespace dt = winrt::Windows::ApplicationModel::DataTransfer;
namespace fs = std::filesystem;
using std::wstring;
using std::vector;
using winrt::com_ptr;
using winrt::check_hresult;

constexpr wchar_t ClassName[] = L"ShotPanel.Flyout.2";
constexpr wchar_t WindowTitle[] = L"ShotPanel • Буфер обмена";
constexpr UINT ToggleMsg = WM_APP + 201, ResultMsg = WM_APP + 202, StopMsg = WM_APP + 203;
constexpr UINT ShowId = 0x5312;
constexpr int PanelW = 456, PanelH = 540;
constexpr int ThumbW = 320, ThumbH = 164;
constexpr size_t MaxItems = 128;
constexpr ULONGLONG MaxPixels = 90000000;
constexpr ULONGLONG DayTicks = 86400ULL * 10000000;
constexpr ULONG_PTR NativeTag = 0x53505632;

struct UniqueHandle {
    HANDLE value{};
    explicit UniqueHandle(HANDLE h = nullptr) : value(h) {}
    UniqueHandle(const UniqueHandle&) = delete;
    UniqueHandle& operator=(const UniqueHandle&) = delete;
    ~UniqueHandle() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};

static ULONGLONG ticks(FILETIME t) {
    return (ULONGLONG(t.dwHighDateTime) << 32) | t.dwLowDateTime;
}
static ULONGLONG nowTicks() {
    FILETIME t{};
    GetSystemTimeAsFileTime(&t);
    return ticks(t);
}
static wstring caption(ULONGLONG stamp) {
    FILETIME ft{DWORD(stamp), DWORD(stamp >> 32)};
    SYSTEMTIME utc{}, local{}, now{};
    GetLocalTime(&now);
    if (!FileTimeToSystemTime(&ft, &utc) ||
        !SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local)) return L"";
    wchar_t result[32]{};
    if (now.wYear == local.wYear && now.wMonth == local.wMonth && now.wDay == local.wDay)
        swprintf_s(result, L"%02d:%02d", local.wHour, local.wMinute);
    else swprintf_s(result, L"%02d.%02d  %02d:%02d", local.wDay, local.wMonth,
                    local.wHour, local.wMinute);
    return result;
}

struct Pixels {
    UINT w{}, h{};
    vector<BYTE> bytes;
};
struct Item {
    enum class Type { Text, Bitmap, Current, File } type{Type::Bitmap};
    wstring id, label, content, preview;
    ULONGLONG stamp{};
    DWORD sequence{};
    UINT width{}, height{};
    Pixels thumb;
    bool text() const { return type == Type::Text; }
    bool file() const { return type == Type::File; }
};
using Entry = std::shared_ptr<const Item>;
using List = vector<Entry>;

static void pumpApartment() {
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

// Async WinRT calls may need a pumping STA. The worker never blocks the flyout.
// Polling is restricted to pending calls. No outstanding lambdas point into the
// mod when it is unloaded.
template<class Operation>
auto waitFor(Operation op, HANDLE stop) {
    auto started = GetTickCount64();
    while (op.Status() == winrt::Windows::Foundation::AsyncStatus::Started) {
        if (GetTickCount64() - started > 4500 ||
            MsgWaitForMultipleObjectsEx(1, &stop, 3, QS_ALLINPUT, MWMO_INPUTAVAILABLE) == WAIT_OBJECT_0) {
            op.Cancel();
            winrt::throw_hresult(E_ABORT);
        }
        pumpApartment();
    }
    return op.GetResults();
}

static fs::path dataFolder() {
    PWSTR path{};
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &path))) return {};
    fs::path base(path);
    CoTaskMemFree(path);
    return base / L"ShotPanel" / L"Temp";
}

static bool realFolder(const fs::path& path) {
    DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) &&
           !(attr & FILE_ATTRIBUTE_REPARSE_POINT);
}
static bool batchName(const wstring& s) {
    return s.size() == 32 && s.find_first_not_of(L"0123456789abcdef") == wstring::npos;
}
static bool numberedPng(const wstring& s) {
    if (s.size() < 6 || s.size() > 10 || !s.ends_with(L".png")) return false;
    return s.find_first_not_of(L"0123456789") == s.size() - 4;
}
static void cleanBatches(const fs::path& root) noexcept {
    try {
        if (root.empty() || !realFolder(root.parent_path()) || !realFolder(root)) return;
        ULONGLONG cutoff = nowTicks() - DayTicks;
        std::error_code ec;
        for (auto& dir : fs::directory_iterator(root, ec)) {
            const auto& d = dir.path();
            if (!batchName(d.filename().wstring()) || !realFolder(d)) continue;
            WIN32_FILE_ATTRIBUTE_DATA a{};
            if (!GetFileAttributesExW(d.c_str(), GetFileExInfoStandard, &a) ||
                ticks(a.ftCreationTime) > cutoff) continue;
            for (auto& file : fs::directory_iterator(d, ec)) {
                const auto& p = file.path();
                if (numberedPng(p.filename().wstring()) &&
                    GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &a) &&
                    !(a.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
                    ticks(a.ftLastWriteTime) < cutoff) DeleteFileW(p.c_str());
            }
            RemoveDirectoryW(d.c_str()); // only empty folders
        }
    } catch (...) {}
}

static fs::path newBatch(const fs::path& root) {
    if (root.empty()) winrt::throw_hresult(E_FAIL);
    for (auto& folder : {root.parent_path(), root}) {
        CreateDirectoryW(folder.c_str(), nullptr);
        if (!realFolder(folder)) winrt::throw_hresult(E_ACCESSDENIED);
    }
    GUID id{};
    check_hresult(CoCreateGuid(&id));
    wchar_t name[40]{};
    StringFromGUID2(id, name, 40);
    wstring hex;
    for (wchar_t c : name) if (iswxdigit(c)) hex += wchar_t(towlower(c));
    if (!batchName(hex)) winrt::throw_hresult(E_FAIL);
    auto dir = root / hex;
    if (!CreateDirectoryW(dir.c_str(), nullptr)) winrt::throw_last_error();
    return dir;
}

struct Imaging {
    com_ptr<IWICImagingFactory> factory;
    HANDLE stop{};
    explicit Imaging(HANDLE cancel) : stop(cancel) {
        check_hresult(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(factory.put())));
    }

    static com_ptr<IWICBitmapFrameDecode> frame(IWICBitmapDecoder* decoder) {
        com_ptr<IWICBitmapFrameDecode> f;
        check_hresult(decoder->GetFrame(0, f.put()));
        UINT w{}, h{};
        check_hresult(f->GetSize(&w, &h));
        if (!w || !h || ULONGLONG(w) * h > MaxPixels) winrt::throw_hresult(E_INVALIDARG);
        return f;
    }
    com_ptr<IWICBitmapFrameDecode> fileFrame(const wstring& path) const {
        com_ptr<IWICBitmapDecoder> decoder;
        check_hresult(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                WICDecodeMetadataCacheOnDemand, decoder.put()));
        return frame(decoder.get());
    }
    com_ptr<IWICBitmapFrameDecode> clipFrame(const dt::DataPackageView& view) const {
        auto ref = waitFor(view.GetBitmapAsync(), stop);
        auto stream = waitFor(ref.OpenReadAsync(), stop);
        if (stream.Size() > 128ULL * 1024 * 1024) winrt::throw_hresult(E_INVALIDARG);
        com_ptr<IStream> bytes;
        check_hresult(CreateStreamOverRandomAccessStream(winrt::get_unknown(stream), IID_PPV_ARGS(bytes.put())));
        // WIC may seek for each scanline. A local stream avoids a round trip
        // through the clipboard broker on each seek.
        const auto size = stream.Size();
        if (size && size <= 32ULL*1024*1024) {
            vector<BYTE> memory(size);
            ULONG pos = 0;
            while (pos < size) {
                ULONG read{};
                check_hresult(bytes->Read(memory.data()+pos, ULONG(size-pos), &read));
                if (!read) winrt::throw_hresult(E_FAIL);
                pos += read;
            }
            bytes = nullptr;
            bytes.attach(SHCreateMemStream(memory.data(), ULONG(size)));
            if (!bytes) winrt::throw_hresult(E_OUTOFMEMORY);
        }
        com_ptr<IWICBitmapDecoder> decoder;
        check_hresult(factory->CreateDecoderFromStream(bytes.get(), nullptr,
                                                       WICDecodeMetadataCacheOnDemand, decoder.put()));
        return frame(decoder.get());
    }
    Pixels resize(IWICBitmapSource* src, UINT maxW, UINT maxH) const {
        UINT w{}, h{};
        check_hresult(src->GetSize(&w, &h));
        double scale = std::min({1., double(maxW)/w, double(maxH)/h});
        Pixels p{std::max(1u, UINT(std::round(w*scale))),
                 std::max(1u, UINT(std::round(h*scale))), {}};
        com_ptr<IWICBitmapScaler> scaler;
        if (scale < 1.) {
            check_hresult(factory->CreateBitmapScaler(scaler.put()));
            check_hresult(scaler->Initialize(src, p.w, p.h, WICBitmapInterpolationModeLinear));
            src = scaler.get();
        }
        com_ptr<IWICBitmapSource> bgra;
        check_hresult(WICConvertBitmapSource(GUID_WICPixelFormat32bppPBGRA, src, bgra.put()));
        p.bytes.resize(size_t(p.w)*p.h*4);
        check_hresult(bgra->CopyPixels(nullptr, p.w*4, UINT(p.bytes.size()), p.bytes.data()));
        return p;
    }
    void thumbnail(Item& item, IWICBitmapSource* src) const {
        check_hresult(src->GetSize(&item.width, &item.height));
        item.thumb = resize(src, ThumbW, ThumbH);
    }
    void save(IWICBitmapSource* src, const fs::path& path) const {
        com_ptr<IWICStream> output;
        check_hresult(factory->CreateStream(output.put()));
        check_hresult(output->InitializeFromFilename(path.c_str(), GENERIC_WRITE));
        com_ptr<IWICBitmapEncoder> encoder;
        check_hresult(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.put()));
        check_hresult(encoder->Initialize(output.get(), WICBitmapEncoderNoCache));
        com_ptr<IWICBitmapFrameEncode> dest;
        check_hresult(encoder->CreateNewFrame(dest.put(), nullptr));
        check_hresult(dest->Initialize(nullptr));
        UINT width{}, height{};
        check_hresult(src->GetSize(&width, &height));
        check_hresult(dest->SetSize(width, height));
        WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
        check_hresult(dest->SetPixelFormat(&fmt));
        com_ptr<IWICBitmapSource> converted;
        check_hresult(WICConvertBitmapSource(fmt, src, converted.put()));
        check_hresult(dest->WriteSource(converted.get(), nullptr));
        check_hresult(dest->Commit());
        check_hresult(encoder->Commit());
    }
};

} // namespace shotpanel

namespace shotpanel {
enum class Task { Refresh, Import, View, Copy, Drag, Clean };
struct Job {
    Task task{};
    unsigned generation{};
    List items;
    vector<fs::path> paths;
    DWORD sequence{};
    DWORD previousSequence{};
};
struct Result {
    Task task{};
    unsigned generation{};
    List items;
    vector<fs::path> paths;
    Pixels pixels;
    DWORD sequence{};
    wstring error;
    unsigned skipped{}, reused{}, decoded{};
};

static void sortNewest(List& data) {
    std::stable_sort(data.begin(), data.end(),
        [](const Entry& a, const Entry& b) {return a->stamp > b->stamp;});
}
static bool sameThumbnail(const Item& a, const Item& b) {
    return a.width == b.width && a.height == b.height &&
           a.thumb.w == b.thumb.w && a.thumb.h == b.thumb.h &&
           a.thumb.bytes == b.thumb.bytes;
}
static wstring historyKey(const dt::ClipboardHistoryItem& entry) {
    auto id = entry.Id();
    return wstring(id.c_str(), id.size());
}
static ULONGLONG historyTime(const dt::ClipboardHistoryItem& entry) {
    return winrt::clock::to_file_time(entry.Timestamp()).value;
}

// Sources and streams are scoped to a single operation. Only display data and
// stable identifiers are shared with the UI, never WinRT or WIC objects.
struct History {
    Imaging imaging;
    HANDLE stop{};
    explicit History(HANDLE cancel) : imaging(cancel), stop(cancel) {}
    void checkStop() const {
        if (WaitForSingleObject(stop, 0) == WAIT_OBJECT_0) winrt::throw_hresult(E_ABORT);
    }
    void read(const Job& job, Result& result) {
        auto& out = result.items;
        std::unordered_map<wstring, Entry> cached;
        for (auto& it : job.items) {
            if (it->file()) out.push_back(it);
            else cached.emplace((it->text()? L"T":L"B") + it->id, it);
        }
        auto history = waitFor(dt::Clipboard::GetHistoryItemsAsync(), stop);
        bool enabled = history.Status() == dt::ClipboardHistoryItemsResultStatus::Success;
        if (!enabled) result.error = L"Включите журнал буфера обмена в параметрах Windows.";
        auto bitmap = dt::StandardDataFormats::Bitmap();
        auto plain = dt::StandardDataFormats::Text();
        size_t textBytes = 0;
        if (enabled) {
            for (const auto& entry : history.Items()) {
                checkStop();
                if (out.size() >= MaxItems) {
                    result.error = L"Показаны только первые 128 записей.";
                    break;
                }
                try {
                    auto id = historyKey(entry);
                    auto stamp = historyTime(entry);
                    auto view = entry.Content();
                    for (bool isText : {true,false}) {
                        if (!view.Contains(isText?plain:bitmap)) continue;
                        const auto saved = cached.find((isText?L"T":L"B") + id);
                        if (saved != cached.end() && saved->second->stamp == stamp) {
                            if (isText) textBytes += 2 * saved->second->content.size();
                            out.push_back(saved->second);
                            ++result.reused;
                            continue;
                        }
                        auto it = std::make_shared<Item>();
                        it->id = id;
                        it->stamp = stamp;
                        it->label = caption(stamp);
                        if (isText) {
                            auto text = waitFor(view.GetTextAsync(), stop);
                            if (text.empty()) continue;
                            if (size_t(text.size())*2 + textBytes > 16u*1024*1024) {
                                ++result.skipped;
                                continue;
                            }
                            textBytes += 2 * text.size();
                            it->type = Item::Type::Text;
                            it->content.assign(text.c_str(), text.size());
                            it->preview = it->content.substr(0, 360);
                            if (!it->preview.empty() && IS_HIGH_SURROGATE(it->preview.back()))
                                it->preview.pop_back();
                        } else {
                            auto img = imaging.clipFrame(view);
                            imaging.thumbnail(*it, img.get());
                            ++result.decoded;
                        }
                        out.push_back(std::move(it));
                    }
                } catch (...) { ++result.skipped; }
            }
        }
        checkStop();
        // A recheck of the same sequence needs no second copy of the active bitmap.
        if (job.sequence && job.sequence == job.previousSequence) {
            for (auto& it : job.items)
                if (it->type==Item::Type::Current && it->sequence==job.sequence) out.push_back(it);
            sortNewest(out);
            return;
        }
        // Windows sometimes omits large bitmaps from clipboard history.
        try {
            auto current = dt::Clipboard::GetContent();
            if (current && current.Contains(bitmap) && job.sequence && job.sequence == GetClipboardSequenceNumber()) {
                auto img = imaging.clipFrame(current);
                auto it = std::make_shared<Item>();
                it->type = Item::Type::Current;
                it->sequence = job.sequence;
                it->stamp = nowTicks();
                it->label = L"Сейчас";
                it->id = L"current:" + std::to_wstring(job.sequence);
                imaging.thumbnail(*it, img.get());
                ++result.decoded;
                auto first = std::find_if(out.begin(), out.end(), [](const Entry& e){
                    return !e->text() && !e->file();
                });
                if (first == out.end() || !sameThumbnail(**first, *it)) {
                    auto old = cached.find(L"B" + it->id);
                    out.push_back(old != cached.end() ? old->second : it);
                }
            }
        } catch (...) { if (out.empty()) ++result.skipped; }
        sortNewest(out);
    }

    void import(const Job& job, Result& result) {
        for (auto& path : job.paths) {
            checkStop();
            if (job.items.size() + result.items.size() >= MaxItems) {
                result.error = L"Достигнут предел в 128 записей.";
                break;
            }
            if (std::any_of(job.items.begin(), job.items.end(),
                    [&](auto& it){return it->file() && it->content==path.native();})) continue;
            try {
                auto it = std::make_shared<Item>();
                it->content = path.native();
                it->id = L"file:" + it->content;
                it->type = Item::Type::File;
                it->label = path.filename().native();
                WIN32_FILE_ATTRIBUTE_DATA a{};
                if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a))
                    winrt::throw_last_error();
                it->stamp = ticks(a.ftLastWriteTime);
                auto img = imaging.fileFrame(it->content);
                imaging.thumbnail(*it, img.get());
                result.items.push_back(std::move(it));
            } catch (...) { ++result.skipped; }
        }
    }

    void resolve(const Job& job, Result& result, const fs::path& root) {
        if (job.items.empty()) winrt::throw_hresult(E_INVALIDARG);
        std::unordered_map<wstring, dt::ClipboardHistoryItem> refs;
        if (std::any_of(job.items.begin(), job.items.end(),
                        [](auto& e){return e->type==Item::Type::Bitmap;})) {
            auto history = waitFor(dt::Clipboard::GetHistoryItemsAsync(), stop);
            if (history.Status() != dt::ClipboardHistoryItemsResultStatus::Success)
                winrt::throw_hresult(E_ACCESSDENIED);
            for (const auto& item : history.Items())
                refs.emplace(historyKey(item), item);
        }
        fs::path folder;
        try {
            for (auto& it : job.items) {
                checkStop();
                com_ptr<IWICBitmapFrameDecode> frame;
                if (it->file()) {
                    WIN32_FILE_ATTRIBUTE_DATA a{};
                    if (!GetFileAttributesExW(it->content.c_str(), GetFileExInfoStandard, &a) ||
                        ticks(a.ftLastWriteTime)!=it->stamp) winrt::throw_hresult(HRESULT_FROM_WIN32(ERROR_FILE_INVALID));
                    frame = imaging.fileFrame(it->content);
                } else if (it->type == Item::Type::Current) {
                    if (GetClipboardSequenceNumber()!=it->sequence) winrt::throw_hresult(HRESULT_FROM_WIN32(ERROR_FILE_INVALID));
                    frame = imaging.clipFrame(dt::Clipboard::GetContent());
                    if (GetClipboardSequenceNumber()!=it->sequence) winrt::throw_hresult(HRESULT_FROM_WIN32(ERROR_FILE_INVALID));
                } else {
                    auto ref = refs.find(it->id);
                    if (ref==refs.end() || historyTime(ref->second)!=it->stamp)
                        winrt::throw_hresult(HRESULT_FROM_WIN32(ERROR_FILE_INVALID));
                    frame = imaging.clipFrame(ref->second.Content());
                }
                if (job.task==Task::View) {
                    result.pixels = imaging.resize(frame.get(), 4096, 4096);
                    return;
                }
                if (folder.empty()) folder = newBatch(root);
                wchar_t name[24]{};
                swprintf_s(name, job.items.size()>=100?L"%03u.png":L"%02u.png",
                           unsigned(result.paths.size()+1));
                result.paths.push_back(folder / name);
                imaging.save(frame.get(), result.paths.back());
            }
        } catch (...) {
            for (const auto& path : result.paths) DeleteFileW(path.c_str());
            if (!folder.empty()) RemoveDirectoryW(folder.c_str());
            result.paths.clear();
            throw;
        }
    }
};

struct Worker {
    UniqueHandle stop{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    UniqueHandle work{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    UniqueHandle cancel{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    std::mutex guard;
    std::deque<Job> pending;
    std::deque<Result> results;
    std::thread thread;
    HWND panel{};
    void start(HWND target,fs::path scratch=dataFolder()) {
        if (!stop.value || !work.value || !cancel.value) winrt::throw_hresult(E_OUTOFMEMORY);
        panel = target;
        thread = std::thread([this,root=std::move(scratch)]{
            bool initialized = false;
            try {
                winrt::init_apartment(winrt::apartment_type::single_threaded);
                initialized = true;
                run(root);
            } catch (...) {
                PostMessageW(panel, ResultMsg, 1, 0);
            }
            if (initialized) winrt::uninit_apartment();
        });
    }
    void shutdown() {
        SetEvent(stop.value);
        invalidate();
        if (thread.joinable()) thread.join();
    }
    ~Worker() { shutdown(); }
    void send(Job job) {
        std::lock_guard lock(guard);
        pending.push_back(std::move(job));
        SetEvent(work.value);
    }
    static void discard(const Result& r) noexcept {
        if (r.paths.empty())return;
        try {
            for (auto& path:r.paths) DeleteFileW(path.c_str());
            RemoveDirectoryW(r.paths.front().parent_path().c_str());
        } catch (...) {}
    }
    void invalidate() {
        std::lock_guard lock(guard);
        SetEvent(cancel.value);
        pending.clear();
        for(auto& r:results)discard(r);
        results.clear();
    }
    std::deque<Result> collect() {
        std::lock_guard lock(guard);
        std::deque<Result> out;
        out.swap(results);
        return out;
    }
    void run(const fs::path& root) {
        History backend(cancel.value);
        cleanBatches(root);
        HANDLE events[]{stop.value, work.value};
        for (;;) {
            DWORD s=MsgWaitForMultipleObjectsEx(2, events, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            if (s==WAIT_OBJECT_0 || s==WAIT_FAILED) return;
            if (s==WAIT_OBJECT_0+2) {pumpApartment();continue;}
            while (WaitForSingleObject(stop.value,0)!=WAIT_OBJECT_0) {
                Job job;
                {
                    std::lock_guard lock(guard);
                    if (pending.empty() || WaitForSingleObject(stop.value,0)==WAIT_OBJECT_0) break;
                    ResetEvent(cancel.value);
                    job = std::move(pending.front());
                    pending.pop_front();
                }
                Result r{job.task, job.generation};
                r.sequence = job.sequence;
                try {
                    switch (job.task) {
                    case Task::Refresh: backend.read(job,r); break;
                    case Task::Import: backend.import(job,r); break;
                    case Task::Clean: cleanBatches(root); continue;
                    default: backend.resolve(job,r,root); break;
                    }
                    if (r.skipped) r.error=L"Не удалось загрузить записей: " + std::to_wstring(r.skipped) + L". Обновите список (F5).";
                } catch (const winrt::hresult_error& e) {
                    r.error = e.code()==HRESULT_FROM_WIN32(ERROR_FILE_INVALID) ?
                        L"Оригинал изменился. Обновите список (F5)." :
                        L"Запись недоступна. Обновите список (F5) или добавьте файл.";
                } catch (...) { r.error = L"Не удалось обработать запись. Повторите попытку."; }
                {
                    std::lock_guard lock(guard);
                    if(WaitForSingleObject(cancel.value,0)==WAIT_OBJECT_0) {discard(r);continue;}
                    results.push_back(std::move(r));
                }
                PostMessageW(panel, ResultMsg, 0, 0);
            }
        }
    }
};
} // namespace shotpanel

namespace shotpanel {
static vector<BYTE> fileDrop(const vector<fs::path>& paths) {
    if (paths.empty()) return {};
    size_t units = 1;
    for (auto& path : paths) units += path.native().size()+1;
    vector<BYTE> bytes(sizeof(DROPFILES)+units*sizeof(wchar_t));
    DROPFILES info{};
    info.pFiles=sizeof(info);
    info.fWide=TRUE;
    memcpy(bytes.data(), &info, sizeof(info));
    size_t offset=sizeof(info);
    for (auto& path : paths) {
        size_t length=(path.native().size()+1)*sizeof(wchar_t);
        memcpy(bytes.data()+offset, path.c_str(), length);
        offset+=length;
    }
    return bytes;
}

static bool copyData(HWND owner, UINT format, const void* src, size_t size) {
    if (!src || !size) return false;
#ifdef SHOTPANEL_TEST
    return format==CF_UNICODETEXT || format==CF_HDROP;
#else
    HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!data) return false;
    auto buffer=GlobalLock(data);
    if (!buffer) { GlobalFree(data);return false; }
    memcpy(buffer,src,size);
    GlobalUnlock(data);
    bool ok=false;
    for(int attempt=0;attempt<6;++attempt) {
        if(OpenClipboard(owner)) {
            ok=EmptyClipboard() && SetClipboardData(format,data)!=nullptr;
            CloseClipboard();
            break;
        }
        Sleep(12);
    }
    if(!ok) GlobalFree(data);
    return ok;
#endif
}
static bool copyText(HWND owner, const wstring& text) {
    return copyData(owner,CF_UNICODETEXT,text.c_str(),(text.size()+1)*sizeof(wchar_t));
}
static bool copyFiles(HWND owner,const vector<fs::path>& paths) {
    auto bytes=fileDrop(paths);
    return copyData(owner,CF_HDROP,bytes.data(),bytes.size());
}

struct PidlDeleter {
    void operator()(ITEMIDLIST* p) const { CoTaskMemFree(p); }
};
using Pidl = std::unique_ptr<ITEMIDLIST,PidlDeleter>;
static Pidl shellId(const fs::path& path) {
    PIDLIST_ABSOLUTE raw{};
    check_hresult(SHParseDisplayName(path.c_str(), nullptr, &raw, 0, nullptr));
    return Pidl(raw);
}
static com_ptr<IDataObject> fileObject(const vector<fs::path>& paths) {
    if (paths.empty()) winrt::throw_hresult(E_INVALIDARG);
    auto dir = paths.front().parent_path();
    auto parent = shellId(dir);
    vector<Pidl> children;
    vector<PCUITEMID_CHILD> ids;
    for (auto& path : paths) {
        if (path.parent_path()!=dir) winrt::throw_hresult(E_INVALIDARG);
        children.push_back(shellId(path));
        ids.push_back(ILFindLastID(children.back().get()));
    }
    com_ptr<IDataObject> object;
    check_hresult(SHCreateDataObject(parent.get(), UINT(ids.size()), ids.data(),
                                     nullptr, IID_PPV_ARGS(object.put())));
    return object;
}

struct DropSource : winrt::implements<DropSource, IDropSource, winrt::non_agile> {
    HANDLE stop{};
    explicit DropSource(HANDLE quit) : stop(quit) {}
    HRESULT STDMETHODCALLTYPE QueryContinueDrag(BOOL escape, DWORD keys) noexcept override {
        if (escape || WaitForSingleObject(stop,0)==WAIT_OBJECT_0) return DRAGDROP_S_CANCEL;
        return (keys & MK_LBUTTON) ? S_OK : DRAGDROP_S_DROP;
    }
    HRESULT STDMETHODCALLTYPE GiveFeedback(DWORD) noexcept override {
        return DRAGDROP_S_USEDEFAULTCURSORS;
    }
};
static bool dragFiles(const vector<fs::path>& paths,HANDLE stop) {
    auto obj = fileObject(paths);
    auto src = winrt::make_self<DropSource>(stop);
    DWORD actual{};
    return DoDragDrop(obj.get(),src.get(),DROPEFFECT_COPY,&actual)==DRAGDROP_S_DROP &&
           (actual&DROPEFFECT_COPY);
}

// Order is independent of the gallery's sort and filter.
struct Gallery {
    List all, visible, selected;
    // 0 all, 1 pictures, 2 text
    int tab{};
    bool oldest{};
    size_t pictures{};
    void rebuild() {
        visible.clear();
        pictures = 0;
        for (auto& it : all) {
            if (!it->text()) ++pictures;
            if (tab==0 || (tab==2)==it->text()) visible.push_back(it);
        }
        if (oldest) std::reverse(visible.begin(),visible.end());
        std::erase_if(selected,[&](auto& it){
            return std::find(all.begin(),all.end(),it)==all.end();
        });
    }
    size_t number(const Entry& item) const {
        auto it=std::find(selected.begin(),selected.end(),item);
        return it==selected.end()?0:size_t(it-selected.begin()+1);
    }
    void toggle(const Entry& item) {
        if (!item || item->text()) return;
        size_t index=number(item);
        if (index) selected.erase(selected.begin()+index-1);
        else selected.push_back(item);
    }
    void selectAll() {
        for(auto& it:visible) if(!it->text() && !number(it)) selected.push_back(it);
    }
    void move(size_t from,size_t to) {
        if(from>=selected.size() || to>=selected.size() || from==to)return;
        auto item=selected[from];
        selected.erase(selected.begin()+from);
        selected.insert(selected.begin()+to,item);
    }
    void reset() {
        selected.clear();
        bool hadFiles=std::erase_if(all,[](const Entry& it){return it->file();})>0;
        if(tab || hadFiles) {tab=0;rebuild();}
    }
};
} // namespace shotpanel


namespace shotpanel {
using Color = UINT32;
constexpr Color Bg=0x171A20, Pane=0x20242C, Tile=0x262B34, Hair=0x353C48;
constexpr Color Ink=0xF5F7FB, Muted=0xB9C4D3, Sky=0x80D7FF, Dark=0x10202D;
struct Box {
    float x{}, y{}, w{}, h{};
    bool hit(float px,float py) const {
        return px>=x && px<x+w && py>=y && py<y+h;
    }
    D2D1_RECT_F bounds() const { return D2D1::RectF(x,y,x+w,y+h); }
};

// The flyout retains a single rendered DIB while the cache is live. Repainting
// an uncovered window normally takes one BitBlt. Direct2D objects stay on the
// panel thread and we never change Explorer's rendering or DPI defaults.
struct Canvas {
    HDC dc{};
    HBITMAP surface{};
    HGDIOBJ original{};
    BYTE* buffer{};
    UINT width{}, height{}, dpi{};
    com_ptr<ID2D1Factory> factory;
    com_ptr<IDWriteFactory> write;
    com_ptr<ID2D1DCRenderTarget> target;
    com_ptr<ID2D1SolidColorBrush> brush;
    std::map<unsigned, com_ptr<IDWriteTextFormat>> fonts;
    std::map<std::weak_ptr<const Item>, com_ptr<ID2D1Bitmap>, std::owner_less<>> bitmaps;
    com_ptr<ID2D1Bitmap> zoom;
    bool dirty=true;

    Canvas() = default;
    Canvas(const Canvas&)=delete;
    Canvas& operator=(const Canvas&)=delete;
    ~Canvas(){ release(); }
    void release() {
        zoom=nullptr;
        bitmaps.clear();
        brush=nullptr;
        target=nullptr;
        if(dc && original) SelectObject(dc,original);
        if(surface) DeleteObject(surface);
        if(dc) DeleteDC(dc);
        dc=nullptr;surface=nullptr;original=nullptr;buffer=nullptr;
        width=height=dpi=0;
        dirty=true;
    }
    void prepare(UINT w,UINT h,UINT scale) {
        if(w==width && h==height && dpi==scale && target && brush) return;
        release();
        if (!factory)
            check_hresult(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,
                          __uuidof(ID2D1Factory),nullptr,factory.put_void()));
        if (!write)
            check_hresult(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),
                            reinterpret_cast<IUnknown**>(write.put())));
        if (!w || !h || w>8192 || h>8192) winrt::throw_hresult(E_INVALIDARG);
        dc=CreateCompatibleDC(nullptr);
        BITMAPINFO info{};
        auto& bi=info.bmiHeader;
        bi.biSize=sizeof(bi);
        bi.biWidth=LONG(w); bi.biHeight=-LONG(h);
        bi.biPlanes=1; bi.biBitCount=32; bi.biCompression=BI_RGB;
        surface=CreateDIBSection(dc,&info,DIB_RGB_COLORS,reinterpret_cast<void**>(&buffer),nullptr,0);
        if (!dc || !surface) winrt::throw_hresult(E_OUTOFMEMORY);
        original=SelectObject(dc,surface);
        auto props=D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
             D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE),float(scale),float(scale));
        check_hresult(factory->CreateDCRenderTarget(&props,target.put()));
        RECT rect{0,0,LONG(w),LONG(h)};
        check_hresult(target->BindDC(dc,&rect));
        target->SetDpi(float(scale),float(scale));
        target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
        check_hresult(target->CreateSolidColorBrush(D2D1::ColorF(Ink),brush.put()));
        width=w;height=h;dpi=scale;dirty=true;
    }
    void begin(Color bg=Bg) {
        std::erase_if(bitmaps, [](auto& kv){return kv.first.expired();});
        target->BeginDraw();
        target->Clear(D2D1::ColorF(bg));
    }
    void end() {
        auto hr=target->EndDraw();
        if(FAILED(hr)){release();winrt::throw_hresult(hr);}
        dirty=false;
    }
    void clip(Box b) {
        target->PushAxisAlignedClip(b.bounds(),D2D1_ANTIALIAS_MODE_ALIASED);
    }
    void unclip(){ target->PopAxisAlignedClip(); }
    ID2D1Brush* color(Color c,float alpha=1) {
        brush->SetColor(D2D1::ColorF(c,alpha));
        return brush.get();
    }
    void fill(Box b,Color c,float radius=0,float alpha=1) {
        if (radius) target->FillRoundedRectangle(D2D1::RoundedRect(b.bounds(),radius,radius),color(c,alpha));
        else target->FillRectangle(b.bounds(),color(c,alpha));
    }
    void border(Box b,Color c,float radius=6,float thickness=1.5f) {
        target->DrawRoundedRectangle(D2D1::RoundedRect(b.bounds(),radius,radius),color(c),thickness);
    }
    void line(float x,float y,float a,float b,Color c,float thickness=1.5f) {
        target->DrawLine({x,y},{a,b},color(c),thickness);
    }
    IDWriteTextFormat* format(UINT size,bool bold,bool center,bool wrap,bool icon) {
        unsigned key=size*16+unsigned(bold)+2*unsigned(center)+4*unsigned(wrap)+8*unsigned(icon);
        auto& font=fonts[key];
        if(!font) {
            check_hresult(write->CreateTextFormat(icon ? L"Segoe MDL2 Assets" : L"Segoe UI",
                nullptr,bold?DWRITE_FONT_WEIGHT_SEMI_BOLD:DWRITE_FONT_WEIGHT_NORMAL,
                DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,float(size),L"ru-RU",font.put()));
            font->SetParagraphAlignment(wrap?DWRITE_PARAGRAPH_ALIGNMENT_NEAR:DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            font->SetTextAlignment(center?DWRITE_TEXT_ALIGNMENT_CENTER:DWRITE_TEXT_ALIGNMENT_LEADING);
            font->SetWordWrapping(wrap?DWRITE_WORD_WRAPPING_WRAP:DWRITE_WORD_WRAPPING_NO_WRAP);
            if(!icon){
                DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER,0,0};
                com_ptr<IDWriteInlineObject> ellipsis;
                if(SUCCEEDED(write->CreateEllipsisTrimmingSign(font.get(),ellipsis.put())))
                    font->SetTrimming(&trim,ellipsis.get());
            }
        }
        return font.get();
    }
    void text(std::wstring_view value, Box b, UINT size=13, Color c=Ink, bool bold=false,
              bool center=false,bool wrap=false,bool icon=false) {
        if(value.empty())return;
        auto font=format(size,bold,center,wrap,icon);
        target->DrawText(value.data(),UINT(value.size()),font,b.bounds(),color(c),D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    void picture(const Entry& item,Box box,const Pixels* large=nullptr,
                 bool actual=false,float panX=0,float panY=0) {
        auto& pix=large?*large:item->thumb;
        if(!pix.w || !pix.h || pix.bytes.empty())return;
        auto& bmp=large?zoom:bitmaps[std::weak_ptr<const Item>(item)];
        if(!bmp){
            auto props=D2D1::BitmapProperties(D2D1::PixelFormat(
                DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED));
            check_hresult(target->CreateBitmap(D2D1::SizeU(pix.w,pix.h),pix.bytes.data(),
                                          pix.w*4,props,bmp.put()));
        }
        float scale=actual?96.f/dpi:std::min(box.w/pix.w,box.h/pix.h);
        float w=pix.w*scale,h=pix.h*scale;
        float dx=std::max(0.f,(w-box.w)*0.5f),dy=std::max(0.f,(h-box.h)*0.5f);
        float left=box.x+(box.w-w)/2+std::clamp(panX,-dx,dx);
        float top=box.y+(box.h-h)/2+std::clamp(panY,-dy,dy);
        clip(box);
        target->DrawBitmap(bmp.get(),D2D1::RectF(left,top,left+w,top+h),1.f,
            actual ? D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR :
                     D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        unclip();
    }
};

enum class Act {
    None, Title, Native, Refresh, Import, Close, Mixed, Pictures, Texts, Sort, All,
    Card, Strip, Clear, Drag, Copy, Back, Toggle, Zoom, Scroll
};
struct Hit {
    Act action{};
    int index{-1};
    bool operator==(const Hit&)const=default;
};
struct Layout {
    float w=PanelW,h=PanelH;
    float scroll{}, strip{};
    static constexpr float top=81, pitch=128, step=70;
    float cardW() const { return (w-34)/2; }
    float bottom(const Gallery& g)const { return h-(g.selected.empty()?32:120); }
    Box gallery(const Gallery& g)const {return {8,top,w-19,bottom(g)-top};}
    Box card(size_t i)const {return {12+(i%2)*(cardW()+6),top+3+(i/2)*pitch-scroll,cardW(),122};}
    Box ribbon(const Gallery& g)const {return {12,bottom(g)+6,w-24,46};}
    Box thumb(const Gallery& g,size_t i)const {return {13+step*i-strip,bottom(g)+7,64,44};}
    float maxScroll(const Gallery& g) const {
        return std::max(0.f,pitch*((g.visible.size()+1)/2)-gallery(g).h);
    }
    float maxStrip(const Gallery& g) const {
        return std::max(0.f,step*g.selected.size()-4-ribbon(g).w);
    }
    Box track(const Gallery& g)const {
        auto area=gallery(g);
        float max=maxScroll(g);
        float length=std::min(area.h,std::max(24.f,area.h*area.h/(max+area.h)));
        return {w-8,top+(max>0?(area.h-length)*scroll/max:0),4,length};
    }
    void clamp(const Gallery& g) {
        scroll=std::clamp(scroll,0.f,maxScroll(g));
        strip=std::clamp(strip,0.f,maxStrip(g));
    }
    Box control(Act a) const {
        switch(a) {
            case Act::Title:return {0,0,w-156,41};
            case Act::Native:return {w-151,7,30,31};
            case Act::Refresh:return {w-118,7,30,31};
            case Act::Import:return {w-85,7,30,31};
            case Act::Close:return {w-41,7,30,31};
            case Act::Mixed:return {12,44,63,29};
            case Act::Pictures:return {80,44,93,29};
            case Act::Texts:return {178,44,77,29};
            case Act::Sort:return {w-183,44,80,29};
            case Act::All:return {w-99,44,89,29};
            case Act::Clear:return {95,h-65,79,32};
            case Act::Copy:return {w-136,h-65,124,32};
            case Act::Drag:return {w-251,h-65,108,32};
            case Act::Back:return {w-111,h-45,99,33};
            case Act::Toggle:return {w-263,h-45,145,33};
            case Act::Zoom:return {10,10,w-20,h-66};
            default:return {};
        }
    }
    Hit hit(const Gallery& g, bool preview,float x,float y) const {
        if(preview) {
            for (Act a:{Act::Back,Act::Toggle,Act::Zoom}) if(control(a).hit(x,y))return {a};
            return {};
        }
        for (Act a:{Act::Title,Act::Native,Act::Refresh,Act::Import,Act::Close,
                    Act::Mixed,Act::Pictures,Act::Texts,Act::Sort,Act::All}) {
            if(a==Act::All && g.tab==2)continue;
            if(control(a).hit(x,y)) return {a};
        }
        if(gallery(g).hit(x,y)) {
            for (size_t i=0;i<g.visible.size();i++) if(card(i).hit(x,y))return {Act::Card,int(i)};
        }
        if (x>=w-11 && y>=top && y<bottom(g) && maxScroll(g)>0)return {Act::Scroll};
        if (!g.selected.empty()) {
            for (Act a:{Act::Copy,Act::Clear,Act::Drag}) if(control(a).hit(x,y))return {a};
            if (ribbon(g).hit(x,y))
                for(size_t i=0;i<g.selected.size();i++)if(thumb(g,i).hit(x,y))return {Act::Strip,int(i)};
        }
        return {};
    }
};
} // namespace shotpanel


namespace shotpanel {
static wstring dimensions(const Entry& e) {
    return std::to_wstring(e->width)+L" × "+std::to_wstring(e->height);
}
struct View {
    Canvas c;
    Layout l;
    Gallery g;
    Hit hover{}, pressed{};
    Entry preview;
    Pixels full;
    bool zoomed{}, dragging{}, loading{}, canWinV=true;
    float panX{},panY{};
    wstring status;
    void clearPreview() {
        full=Pixels{};
        c.zoom=nullptr;
        preview.reset();
        panX=panY=0;
        zoomed=false;
    }
    void button(Act a, const wstring& label, Color bg=Tile,Color fg=Ink,
                bool bold=false,UINT size=13,bool icon=false) {
        auto b=l.control(a);
        if(hover.action==a) {
            if(a==Act::Close) {bg=0x9E3D4D;fg=Ink;}
            else if(bg==Sky) bg=0xA8E5FF;
            else bg=0x353E4B;
        }
        if(bg!=Bg)c.fill(b,bg,6);
        c.text(label,b,size,fg,bold,true,false,icon);
    }
    void mark(float x,float y,float d,size_t index) {
        Box spot{x,y,d,d};
        if(index){
            c.fill(spot,Sky,d/2);
            c.text(std::to_wstring(index),spot,index>99?10:(d>20?13:11),Dark,true,true);
        } else {
            c.fill(spot,0x14171C,d/2,.83f);
            c.border(spot,0xE2E9F0,d/2,1.3f);
        }
    }
    void toolbar() {
        c.text(L"\uE718",{11,7,21,31},15,Sky,false,true,false,true);
        c.text(L"Буфер обмена",{36,5,129,34},17,Ink,true);
        Box key{166,12,canWinV?60.f:110.f,21};
        c.fill(key,Tile,5);
        c.text(canWinV?L"Win + V":L"Ctrl + Shift + F8",key,11,Muted,false,true);
        auto native=l.control(Act::Native);
        button(Act::Native,L"",Bg);
        for (int i=0;i<4;i++) c.fill({native.x+8+8*(i%2),native.y+8+8*(i/2),6,6},Muted);
        button(Act::Refresh,L"\uE72C",Bg,Muted,false,15,true);
        button(Act::Import,L"\uE8B7",Bg,Muted,false,16,true);
        c.line(l.w-48,14,l.w-48,30,Hair,1);
        button(Act::Close,L"\uE8BB",Bg,Muted,false,13,true);
        auto tab=[&](Act a,int id,const wchar_t* name,size_t count){
            button(a,wstring(name)+L"  "+std::to_wstring(count),id==g.tab?Sky:Tile,
                   id==g.tab?Dark:Muted,id==g.tab,13);
        };
        tab(Act::Mixed,0,L"Все",g.all.size());
        tab(Act::Pictures,1,L"Снимки",g.pictures);
        tab(Act::Texts,2,L"Текст",g.all.size()-g.pictures);
        button(Act::Sort,g.oldest?L"↑ Старые":L"↓ Новые",Bg,Muted,false,12);
        if(g.tab!=2) button(Act::All,L"Все снимки",Bg,g.pictures>g.selected.size()?Sky:Muted,false,12);
    }
    void tile(const Entry& item,Box b,int i) {
        bool over=hover==Hit{Act::Card,i};
        size_t n=g.number(item);
        c.fill(b,over?0x303743:Tile,7);
        c.clip(b);
        if(item->text()){
            c.text(item->preview,{b.x+10,b.y+8,b.w-20,b.h-36},13,Ink,false,false,true);
        }else{
            c.picture(item,{b.x+3,b.y+3,b.w-6,b.h-27});
            mark(b.x+b.w-28,b.y+6,22,n);
        }
        c.text(item->label,{b.x+8,b.y+b.h-23,b.w-101,20},12,Ink);
        c.text(item->text()?L"Копировать":dimensions(item),{b.x+b.w-96,b.y+b.h-23,94,20},
               12,item->text()?Sky:Muted,false,true);
        c.unclip();
        if(n || over)c.border(b,n?Sky:0x516479,7,n?1.6f:1.f);
    }
    void gallery() {
        auto area=l.gallery(g);
        c.clip(area);
        if(g.visible.empty()) {
            wstring empty=loading?L"Загружаю историю…":g.tab==2?L"Скопируйте текст и нажмите F5":
                g.tab==1?L"Сделайте снимок с помощью Win + Shift + S":L"В истории пока нет записей";
            c.text(empty,area,15,Muted,false,true);
        }
        for(size_t i=0;i<g.visible.size();i++) {
            auto b=l.card(i);
            if(b.y+b.h<=area.y) continue;
            if(b.y>=area.y+area.h)break;
            tile(g.visible[i],b,int(i));
        }
        c.unclip();
        if(l.maxScroll(g)>0)c.fill(l.track(g),hover.action==Act::Scroll?Sky:0x647083,2);
    }
    wstring hint()const {
        if(!status.empty())return status;
        if(loading) return L"Обновляю историю…";
        switch(hover.action){
        case Act::Title:return L"Перетащите заголовок, чтобы закрепить панель в другом месте.";
        case Act::Native:return L"Открыть стандартную историю Windows";
        case Act::Import:return L"Добавить изображения из папки";
        case Act::Refresh:return L"Обновить список из истории Windows (F5)";
        case Act::Close:return L"Скрыть панель и сбросить выбор (Esc)";
        case Act::Strip:return L"Перетаскивайте снимки в нужном порядке. Клик удалит снимок.";
        case Act::Drag:return L"Зажмите кнопку и тяните группу файлов в окно чата.";
        case Act::Sort:return g.oldest?L"Сначала старые. Нажмите, чтобы увидеть новые.":L"Сначала новые. Нажмите, чтобы увидеть старые.";
        case Act::All:return L"Добавить все снимки к выбранным (Ctrl + A)";
        case Act::Card:
            if (size_t(hover.index)<g.visible.size()) {
                auto& it=g.visible[hover.index];
                if(it->text())return L"Клик копирует текст. Правый клик открывает весь текст.";
                if(it->file())return it->label;
                return L"Клик меняет выбор. Правый клик увеличивает снимок.";
            }
            break;
        default: break;
        }
        if(!g.selected.empty()) return L"Меняйте порядок мышью. После копирования вставьте через Ctrl + V.";
        if(g.tab==2) return L"Клик копирует текст. Правый клик открывает весь текст.";
        if(g.tab==1) return L"Выбирайте снимки по порядку. Правый клик увеличит снимок.";
        return L"Клик по тексту копирует его. Снимки отмечайте по порядку.";
    }
    void footer() {
        auto y=l.bottom(g);
        c.fill({0,y,l.w,l.h-y},Pane);
        c.line(0,y,l.w,y,Hair,1);
        if(!g.selected.empty()) {
            c.clip(l.ribbon(g));
            for(size_t i=0;i<g.selected.size();i++) {
                Box b=l.thumb(g,i);
                if(b.x+b.w<12 || b.x>=l.w-12) continue;
                c.fill(b,Tile,5);
                c.picture(g.selected[i],{b.x+1,b.y+1,b.w-2,b.h-2});
                mark(b.x+1,b.y+1,18,i+1);
                if(hover==Hit{Act::Strip,int(i)})c.border(b,Sky,5);
            }
            c.unclip();
            if(l.maxStrip(g)>0) {
                auto r=l.ribbon(g);
                float len=r.w*r.w/(r.w+l.maxStrip(g));
                c.fill({r.x+(r.w-len)*l.strip/l.maxStrip(g),r.y+r.h+1,len,2},0x687588,1);
            }
            auto n=std::to_wstring(g.selected.size());
            c.text(L"Выбрано: "+n,{12,l.h-65,83,32},13,Ink,true);
            button(Act::Clear,L"Сбросить",Pane,Sky,false,12);
            button(Act::Drag,L"⠿  Перетащить",0x303641);
            button(Act::Copy,L"Копировать  ·  "+n,Sky,Dark,true);
        }
        c.text(hint(),{12,l.h-30,l.w-24,28},12,status.empty()?Muted:Sky);
    }
    void previewScreen() {
        auto b=l.control(Act::Zoom);
        if(!preview->text()){
            c.picture(preview,b,full.bytes.empty()?nullptr:&full,zoomed,panX,panY);
            c.text(status.empty()?dimensions(preview):status,{12,l.h-45,l.w-280,33},12,Muted);
        } else c.text(L"Фрагмент — Ctrl + C",{12,l.h-45,l.w-280,33},12,Muted);
        button(Act::Back,L"Назад   Esc",Tile,Ink);
        button(Act::Toggle,preview->text()?L"Копировать текст":
                g.number(preview)?L"Убрать из выбора":L"Выбрать",Sky,Dark,true);
    }
    void render(UINT width,UINT height,UINT dpi) {
        c.prepare(width,height,dpi);
        if(!c.dirty)return;
        l.clamp(g);
        c.begin();
        try {
            if(preview) previewScreen();
            else {toolbar();gallery();footer();}
            c.border({.5f,.5f,l.w-1,l.h-1},0x424B58,7,1);
            c.end();
        } catch(...) { c.release(); throw; }
    }
};
} // namespace shotpanel

namespace shotpanel {
static bool keyDown(int key) { return (GetAsyncKeyState(key)&0x8000)!=0; }
static bool modifiersFree() {
    return !keyDown(VK_SHIFT) && !keyDown(VK_CONTROL) && !keyDown(VK_MENU);
}
static INPUT key(WORD code, DWORD flags=0) {
    INPUT i{};
    i.type=INPUT_KEYBOARD;
    i.ki.wVk=code;
    i.ki.dwFlags=flags;
    i.ki.dwExtraInfo=NativeTag;
    return i;
}
static void openNative() {
    if(!modifiersFree() || keyDown(VK_LWIN) || keyDown(VK_RWIN) || keyDown('V')) return;
    INPUT keys[]{key(VK_LWIN,KEYEVENTF_EXTENDEDKEY),key('V'),key('V',KEYEVENTF_KEYUP),
                 key(VK_LWIN,KEYEVENTF_EXTENDEDKEY|KEYEVENTF_KEYUP)};
    SendInput(4,keys,sizeof(INPUT));
}

// The shell already owns Win+V. Only handle that chord, never record input.
// A separate message loop keeps the callback independent of paints and OLE.
struct Shortcut {
    inline static HWND destination{};
    inline static bool consumed{};
    UniqueHandle quit{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
    UniqueHandle ready{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
    std::thread thread;
    bool active{};

    static LRESULT CALLBACK filter(int code,WPARAM wp,LPARAM lp) noexcept {
        if(code==HC_ACTION) {
            auto* data=reinterpret_cast<const KBDLLHOOKSTRUCT*>(lp);
            if(data->vkCode=='V' && data->dwExtraInfo!=NativeTag) {
                bool up=(data->flags & LLKHF_UP)!=0;
                if(consumed) {
                    if(up)consumed=false;
                    return 1;
                }
                if(!up && (keyDown(VK_LWIN) || keyDown(VK_RWIN)) && modifiersFree()
                        && PostMessageW(destination,ToggleMsg,0,0)) {
                    consumed=true;
                    // Prevent opening Start when the lone Windows key goes up.
                    INPUT mask[]{key(0xE8),key(0xE8,KEYEVENTF_KEYUP)};
                    SendInput(2,mask,sizeof(INPUT));
                    return 1;
                }
            }
        }
        return CallNextHookEx(nullptr,code,wp,lp);
    }
    bool start(HWND window,HINSTANCE module) {
        if(!quit.value || !ready.value)return false;
        thread=std::thread([this,window,module]{
            destination=window;
            consumed=false;
            HHOOK hook=SetWindowsHookExW(WH_KEYBOARD_LL,filter,module,0);
            active=hook!=nullptr;
            SetEvent(ready.value);
            if(!hook)return;
            while(MsgWaitForMultipleObjectsEx(1,&quit.value,INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE)
                    ==WAIT_OBJECT_0+1) pumpApartment();
            UnhookWindowsHookEx(hook);
            destination=nullptr;
        });
        WaitForSingleObject(ready.value,INFINITE);
        return active;
    }
    void end() {
        SetEvent(quit.value);
        if(thread.joinable())thread.join();
    }
    ~Shortcut(){end();}
};

static bool cloaked(HWND window) {
    DWORD value{};
    return SUCCEEDED(DwmGetWindowAttribute(window,DWMWA_CLOAKED,&value,sizeof(value))) && value;
}
static void bringToDesktop(HWND window, HWND foreground) {
    if(!foreground || foreground==window || !cloaked(window))return;
    com_ptr<IVirtualDesktopManager> desks;
    if(FAILED(CoCreateInstance(CLSID_VirtualDesktopManager,nullptr,CLSCTX_ALL,
                                IID_PPV_ARGS(desks.put()))))return;
    BOOL here{};
    GUID id{};
    if(SUCCEEDED(desks->IsWindowOnCurrentVirtualDesktop(window,&here)) && !here &&
       SUCCEEDED(desks->GetWindowDesktopId(foreground,&id)) && id!=GUID_NULL)
        desks->MoveWindowToDesktop(window,id);
}

struct Placement {
    wchar_t display[CCHDEVICENAME]{};
    int left{},top{};
    HMONITOR match{};
    static BOOL CALLBACK find(HMONITOR monitor,HDC,LPRECT,LPARAM data) noexcept {
        auto& self=*reinterpret_cast<Placement*>(data);
        MONITORINFOEXW mi{};
        mi.cbSize=sizeof(mi);
        if(GetMonitorInfoW(monitor,&mi) && !lstrcmpiW(mi.szDevice,self.display)){
            self.match=monitor;
            return FALSE;
        }
        return TRUE;
    }
    void load() {
#ifndef SHOTPANEL_TEST
        if(Wh_GetStringValue(L"Monitor",display,std::size(display))){
            left=Wh_GetIntValue(L"Left",0);
            top=Wh_GetIntValue(L"Top",0);
            return;
        }
        // Read only the three placement fields saved by 1.0, once.
        auto temp=dataFolder();
        if(temp.empty())return;
        auto file=temp.parent_path()/L"location.txt";
        UniqueHandle handle{CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,
                                        OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr)};
        char buf[192]{};
        DWORD length{};
        if(handle.value==INVALID_HANDLE_VALUE ||
           !ReadFile(handle.value,buf,sizeof(buf)-1,&length,nullptr))return;
        const char* p=buf;
        if(!memcmp(p,"\xEF\xBB\xBF",3))p+=3;
        char name[32]{};
        if(sscanf(p,"%31s %d %d",name,&left,&top)==3)
            MultiByteToWideChar(CP_UTF8,0,name,-1,display,int(std::size(display)));
#endif
    }
    void save(HWND window) {
        RECT r{};
        MONITORINFOEXW mi{};
        mi.cbSize=sizeof(mi);
        if(!GetWindowRect(window,&r) ||
           !GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&mi))return;
        wcscpy_s(display,mi.szDevice);
        left=r.left-mi.rcWork.left;
        top=r.top-mi.rcWork.top;
#ifndef SHOTPANEL_TEST
        Wh_SetStringValue(L"Monitor",display);
        Wh_SetIntValue(L"Left",left);
        Wh_SetIntValue(L"Top",top);
#endif
    }
    RECT geometry(UINT& dpi) {
        match=nullptr;
        if(display[0])EnumDisplayMonitors(nullptr,nullptr,find,reinterpret_cast<LPARAM>(this));
        auto mon=match ? match : MonitorFromPoint(POINT{},MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO info{sizeof(info)};
        if(!GetMonitorInfoW(mon,&info))SystemParametersInfoW(SPI_GETWORKAREA,0,&info.rcWork,0);
        auto r=info.rcWork;
        UINT x=96,y=96;
        if(FAILED(GetDpiForMonitor(mon,MDT_EFFECTIVE_DPI,&x,&y)))x=96;
        int w=std::max(1L,r.right-r.left), h=std::max(1L,r.bottom-r.top);
        // Keep the entire toolbar and footer reachable on a short work area.
        dpi=std::max(1,std::min({int(x),(w-8)*96/PanelW,(h-8)*96/PanelH}));
        int pw=MulDiv(PanelW,dpi,96),ph=MulDiv(PanelH,dpi,96);
        int dx=std::max(0,w-pw),dy=std::max(0,h-ph), margin=MulDiv(16,dpi,96);
        int px=r.left+std::clamp(match?left:dx-margin,0,dx);
        int py=r.top+std::clamp(match?top:dy-margin,0,dy);
        return {px,py,px+pw,py+ph};
    }
};
} // namespace shotpanel

namespace shotpanel {
constexpr UINT_PTR Expire=1, Changed=2, Status=3, Housekeeping=4, Reposition=5, RetryKey=6;

struct Ui {
    HINSTANCE module{};
    HWND window{}, edit{}, previous{};
    HANDLE stop{};
    HFONT font{};
    HBRUSH editBackground{};
    com_ptr<IFileOpenDialog> dialog;
    Placement placement;
    View v;
    Worker worker;
    Shortcut shortcut;
    UINT dpi=96, cacheMinutes=5;
    bool enabled=true, fallback{}, listening{}, sessions{}, shown{}, positioning{}, moving{}, closing{};
    bool draggingOut{}, pendingRefresh{}, valid{}, failed{}, tracking{};
    bool forceRefresh{};
    DWORD sequence{};
    unsigned generation{};
    std::optional<Task> busy;
    float startX{}, startY{}, panX{}, panY{}, offset{};
    ULONGLONG hiddenAt{};
#ifdef SHOTPANEL_TEST
    unsigned requests{};
    DWORD testSequence=1;
#endif

    DWORD currentSequence() const {
#ifdef SHOTPANEL_TEST
        return testSequence;
#else
        return GetClipboardSequenceNumber();
#endif
    }
    void redraw() {
        v.c.dirty=true;
        if(shown)InvalidateRect(window,nullptr,FALSE);
    }
    void say(wstring message,UINT timeout=3500) {
        KillTimer(window,Status);
        v.status=std::move(message);
        if(!v.status.empty() && timeout)SetTimer(window,Status,timeout,nullptr);
        redraw();
    }
    void positionEdit() {
        if(!edit || !v.preview || !v.preview->text())return;
        auto area=v.l.control(Act::Zoom);
        auto px=[&](float x){return int(std::round(x*dpi/96.f));};
        SetWindowPos(edit,nullptr,px(area.x+6),px(area.y+6),px(area.w-12),px(area.h-12),
                     SWP_NOZORDER|SWP_NOACTIVATE);
        HFONT next=CreateFontW(-px(16),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
                      OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
        if(next) {
            SendMessageW(edit,WM_SETFONT,reinterpret_cast<WPARAM>(next),TRUE);
            if(font)DeleteObject(font);
            font=next;
        }
    }
    void place() {
        if(positioning || moving)return;
        UINT old=dpi;
        auto r=placement.geometry(dpi);
        positioning=true;
        SetWindowPos(window,HWND_TOPMOST,r.left,r.top,r.right-r.left,r.bottom-r.top,
                     SWP_NOACTIVATE|SWP_NOOWNERZORDER);
        positioning=false;
        if(old!=dpi){positionEdit();redraw();}
    }
    bool exposed() const {
        if(!shown || !IsWindowVisible(window) || IsIconic(window) ||
           !(GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_TOPMOST) || cloaked(window))return false;
        RECT r{};
        if(!GetWindowRect(window,&r))return false;
        LONG x=(r.left+r.right)/2;
        for(LONG y:{r.top+18,(r.top+r.bottom)/2})
            if(GetAncestor(WindowFromPoint({x,y}),GA_ROOT)==window)return true;
        return false;
    }
    void cancelInput() {
        if(GetCapture()==window)ReleaseCapture();
        v.pressed={};
        v.dragging=false;
    }
    void cancelJob() {
        ++generation;
        worker.invalidate();
        busy.reset();
        v.loading=false;
    }
    void purge() {
        KillTimer(window,Expire);
        cancelJob();
        v.g=Gallery{};
        v.l=Layout{};
        v.clearPreview();
        v.c.release();
        sequence=0;
        valid=false;
        pendingRefresh=forceRefresh=false;
        hiddenAt=0;
    }
    void begin(Job job) {
        if(failed){say(L"Загрузка недоступна. Перезапустите мод в Windhawk.");return;}
        job.generation=++generation;
        busy=job.task;
        v.loading=job.task==Task::Refresh;
        KillTimer(window,Status);
        v.status=job.task==Task::Import?L"Добавляю изображения…":
                 job.task==Task::Copy?L"Готовлю PNG…":
                 job.task==Task::Drag?L"Готовлю PNG, держите кнопку мыши…":
                 job.task==Task::View?L"Загружаю снимок…":L"";
#ifdef SHOTPANEL_TEST
        ++requests;
#endif
        worker.send(std::move(job));
        redraw();
    }
    void refresh(bool force=false) {
        if(!shown || closing)return;
        // Don't reshuffle the gallery under an active selection.
        if(!force && !forceRefresh && !v.g.selected.empty()) {
            KillTimer(window,Changed);
            pendingRefresh=true;
            return;
        }
        if(busy || v.preview || draggingOut || dialog || moving || v.pressed.action!=Act::None){
            pendingRefresh=true;
            forceRefresh|=force;
            return;
        }
        KillTimer(window,Changed);
        force|=forceRefresh;
        pendingRefresh=forceRefresh=false;
        auto n=currentSequence();
        if(!force && valid && n && n==sequence)return;
        begin({Task::Refresh,0,v.g.all,{},n,force?0:sequence});
    }
    void resumeRefresh() {
        if(pendingRefresh && shown && !closing) SetTimer(window,Changed,130,nullptr);
    }
    void show() {
        if(closing || dialog || draggingOut)return;
        KillTimer(window,Expire);
        if(hiddenAt && GetTickCount64()-hiddenAt>=60000ULL*cacheMinutes)purge();
        hiddenAt=0;
        auto foreground=GetForegroundWindow();
        if(foreground && GetAncestor(foreground,GA_ROOT)!=window)previous=foreground;
        bringToDesktop(window,foreground);
        place();
        shown=true;
        if(!v.preview && !busy)refresh();
        ShowWindow(window,IsIconic(window)?SW_RESTORE:SW_SHOW);
        SetWindowPos(window,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_SHOWWINDOW);
        SetForegroundWindow(window);
        SetFocus(v.preview && v.preview->text()?edit:window);
        InvalidateRect(window,nullptr,FALSE);
        UpdateWindow(window);
    }
    void back() {
        if(!v.preview)return;
        if(busy==Task::View)cancelJob();
        if(v.preview->text()){
            ShowWindow(edit,SW_HIDE);
            SetWindowTextW(edit,L"");
            if(shown)SetFocus(window);
        }
        v.clearPreview();
        v.hover={};
        say(L"");
        resumeRefresh();
    }
    void hide(bool restore=true) {
        if(dialog)dialog->Close(HRESULT_FROM_WIN32(ERROR_CANCELLED));
        if(!shown)return;
        bool giveBack=GetForegroundWindow()==window && restore;
        shown=false;
        ShowWindow(window,SW_HIDE);
        if(giveBack && previous && IsWindow(previous) && IsWindowVisible(previous) &&
           !IsIconic(previous) && !cloaked(previous))SetForegroundWindow(previous);
        previous=nullptr;
        cancelInput();
        if(busy)cancelJob();
        if(v.preview)back();
        for(auto id:{Changed,Status,Reposition})KillTimer(window,id);
        pendingRefresh=forceRefresh=false;
        if(!cacheMinutes || closing){v.status.clear();v.hover={};purge();return;}
        if(v.g.tab || !v.g.selected.empty() || v.l.scroll || v.l.strip ||
           v.hover.action!=Act::None || !v.status.empty() || v.loading ||
           std::any_of(v.g.all.begin(),v.g.all.end(),[](auto& e){return e->file();}))
            v.c.dirty=true;
        v.g.reset();
        std::erase_if(v.c.bitmaps,[](auto& kv){return kv.first.expired();});
        v.l.scroll=v.l.strip=0;
        v.hover={};
        v.status.clear();
        hiddenAt=GetTickCount64();
        SetTimer(window,Expire,cacheMinutes*60000,nullptr);
    }
    void toggle() {
        if(closing || draggingOut)return;
        if(dialog || exposed())hide();
        else show();
    }
    void selectionChanged(bool added) {
        if(added)v.l.strip=v.l.maxStrip(v.g);
        v.l.clamp(v.g);
        say(L"");
        if(v.g.selected.empty())resumeRefresh();
    }
    void textToClipboard(Entry e) {
        if(!e || !e->text())return;
        if(std::any_of(v.g.selected.begin(),v.g.selected.end(),
                       [](auto& i){return i->type==Item::Type::Current;})) {
            back();
            say(L"Сначала скопируйте снимок, которого нет в журнале.");
            return;
        }
        if(!copyText(window,e->content)){back();say(L"Буфер занят. Попробуйте ещё раз.");return;}
        if(v.g.selected.empty())hide();
        else {back();say(L"Текст скопирован. Выбор снимков сохранён.");}
    }
    void preview(Entry entry) {
        if(!entry || busy || v.preview)return;
        v.preview=entry;
        v.hover={};
        if(entry->text()){
            positionEdit();
            SetWindowTextW(edit,entry->content.c_str());
            SendMessageW(edit,EM_SETSEL,0,0);
            ShowWindow(edit,SW_SHOW);
            SetFocus(edit);
            say(L"");
        } else begin({Task::View,0,{entry}});
    }
    void transfer(Task kind) {
        if(busy || v.g.selected.empty() || v.preview || draggingOut)return;
        begin({kind,0,v.g.selected});
    }
    void complete(Result& r) {
        if(closing || !shown || r.generation!=generation || busy!=r.task) {
            Worker::discard(r);
            return;
        }
        busy.reset();
        v.loading=false;
        switch(r.task) {
            case Task::Refresh:
                cancelInput();
                v.hover={};
                v.g.all=std::move(r.items);
                v.g.rebuild();
                sequence=r.sequence;
                valid=r.error.empty();
                if(currentSequence()!=sequence)pendingRefresh=true;
                break;
            case Task::Import:
                v.g.all.insert(v.g.all.end(),r.items.begin(),r.items.end());
                sortNewest(v.g.all);
                v.g.tab=1;
                v.g.rebuild();
                v.l.scroll=0;
                if(r.error.empty())r.error=L"Добавлено снимков: "+std::to_wstring(r.items.size());
                break;
            case Task::View:
                if(!v.preview)return;
                if(r.pixels.bytes.empty())back();
                else {v.c.zoom=nullptr;v.full=std::move(r.pixels);}
                break;
            case Task::Copy:
                if(!r.paths.empty()){
                    if(copyFiles(window,r.paths)){hide();return;}
                    Worker::discard(r);
                    r.error=L"Буфер занят. Попробуйте ещё раз.";
                }
                break;
            case Task::Drag:
                if(!r.paths.empty()){
                    if(!keyDown(VK_LBUTTON)) {
                        Worker::discard(r);
                        r.error=L"Удерживайте кнопку мыши, пока не появится значок файла.";
                    } else {
                        draggingOut=true;
                        bool dropped=false;
                        try {dropped=dragFiles(r.paths,stop);}catch(...){}
                        draggingOut=false;
                        if(dropped){hide(false);return;}
                        Worker::discard(r);
                        r.error=L"Перетаскивание отменено.";
                    }
                }
                break;
            default:return;
        }
        v.l.clamp(v.g);
        say(std::move(r.error),5000);
        resumeRefresh();
    }
    void importFiles() {
        if(dialog || busy || v.preview)return;
        if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(dialog.put())))){
            say(L"Не удалось открыть окно выбора файлов.");
            return;
        }
        FILEOPENDIALOGOPTIONS options{};
        dialog->GetOptions(&options);
        dialog->SetOptions(options|FOS_ALLOWMULTISELECT|FOS_FORCEFILESYSTEM|FOS_FILEMUSTEXIST|
                           FOS_NOCHANGEDIR|FOS_DONTADDTORECENT);
        COMDLG_FILTERSPEC types[]={{L"Изображения",L"*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tiff;*.webp"}};
        dialog->SetFileTypes(1,types);
        dialog->SetTitle(L"Добавить изображения");
        com_ptr<IShellItemArray> files;
        if(SUCCEEDED(dialog->Show(window)))dialog->GetResults(files.put());
        dialog=nullptr;
        resumeRefresh();
        if(closing || !shown || !files)return;
        DWORD count{};
        files->GetCount(&count);
        Job job{Task::Import,0,v.g.all};
        for(DWORD i=0;i<count && i<MaxItems;++i){
            com_ptr<IShellItem> file;
            PWSTR path{};
            if(SUCCEEDED(files->GetItemAt(i,file.put())) &&
               SUCCEEDED(file->GetDisplayName(SIGDN_FILESYSPATH,&path))){
                job.paths.emplace_back(path);
                CoTaskMemFree(path);
            }
        }
        if(!job.paths.empty())begin(std::move(job));
    }


    Entry entry(Hit hit) const {
        if(hit.action==Act::Card && size_t(hit.index)<v.g.visible.size())return v.g.visible[hit.index];
        if(hit.action==Act::Strip && size_t(hit.index)<v.g.selected.size())return v.g.selected[hit.index];
        return {};
    }
    void act(Hit hit) {
        if(!shown || closing || draggingOut || dialog)return;
        if(hit.action==Act::Close){hide();return;}
        if(hit.action==Act::Back){back();return;}
        if(hit.action==Act::Native){
            if(v.g.selected.empty()){hide();purge();}
            openNative();
            return;
        }
        if(hit.action==Act::Refresh){if(!v.preview)refresh(true);return;}
        if(busy==Task::Refresh && hit.action==Act::Import){cancelJob();pendingRefresh=true;}
        if(busy && busy!=Task::Refresh && busy!=Task::View)return;
        switch(hit.action) {
            case Act::Mixed:case Act::Pictures:case Act::Texts:
                v.g.tab=int(hit.action)-int(Act::Mixed);
                v.g.rebuild();
                v.l.scroll=0;
                say(L"");
                break;
            case Act::Sort:
                v.g.oldest=!v.g.oldest;
                v.g.rebuild();
                v.l.scroll=0;
                say(L"");
                break;
            case Act::All:
                v.g.selectAll();
                selectionChanged(true);
                break;
            case Act::Card:case Act::Strip:{
                auto e=entry(hit);
                if(!e)break;
                if(e->text())textToClipboard(e);
                else {v.g.toggle(e);selectionChanged(v.g.number(e)!=0);}
                break;
            }
            case Act::Clear:
                v.g.selected.clear();
                selectionChanged(false);
                break;
            case Act::Toggle:
                if(v.preview) {
                    auto e=v.preview;
                    if(e->text())textToClipboard(e);
                    else {v.g.toggle(e);back();selectionChanged(v.g.number(e)!=0);}
                }
                break;
            case Act::Zoom:
                if(v.preview && !v.preview->text()) {
                    v.zoomed=!v.zoomed;
                    v.panX=v.panY=0;
                    redraw();
                }
                break;
            case Act::Copy: transfer(Task::Copy);break;
            case Act::Drag: say(L"Зажмите кнопку и тяните снимки в нужное окно.");break;
            case Act::Import:importFiles();break;
            default:break;
        }
    }
    Hit at(float x,float y) const {return v.l.hit(v.g,bool(v.preview),x,y);}
    float dip(int n)const {return float(n)*96/dpi;}
    POINT client(LPARAM lp)const {
        POINT p{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        ScreenToClient(window,&p);
        return p;
    }
    void hover(Hit hit) {
        if(v.hover!=hit){v.hover=hit;redraw();}
    }
    void scrollTo(float y) {
        auto bar=v.l.track(v.g);
        float extent=v.l.gallery(v.g).h-bar.h;
        if(extent>0)v.l.scroll=(y-v.l.top-offset)*v.l.maxScroll(v.g)/extent;
        v.l.clamp(v.g);
        redraw();
    }
    void press(float x,float y) {
        if(!shown || closing || dialog || draggingOut)return;
        v.pressed=at(x,y);
        if(v.pressed.action==Act::None)return;
        startX=x;startY=y;
        panX=v.panX;panY=v.panY;
        v.dragging=false;
        SetCapture(window);
        if(v.pressed.action==Act::Scroll) {
            auto bar=v.l.track(v.g);
            offset=y>=bar.y && y<=bar.y+bar.h?y-bar.y:bar.h/2;
            scrollTo(y);
        }
    }
    void motion(float x,float y) {
        if(!tracking) {
            TRACKMOUSEEVENT t{sizeof(t),TME_LEAVE,window,0};
            tracking=TrackMouseEvent(&t);
        }
        if(v.pressed.action==Act::None){hover(at(x,y));return;}
        if(v.pressed.action==Act::Scroll){scrollTo(y);return;}
        if(!v.dragging && std::abs(x-startX)<4 && std::abs(y-startY)<4)return;
        v.dragging=true;
        switch(v.pressed.action){
            case Act::Strip: {
                if(v.g.selected.empty())break;
                if(x<26)v.l.strip-=9;
                if(x>v.l.w-26)v.l.strip+=9;
                v.l.clamp(v.g);
                int target=std::clamp(int((x-10+v.l.strip)/v.l.step),0,int(v.g.selected.size())-1);
                v.g.move(v.pressed.index,target);
                v.pressed.index=target;
                v.hover=v.pressed;
                redraw();
                break;
            }
            case Act::Zoom:
                if(v.zoomed) {
                    auto b=v.l.control(Act::Zoom);
                    float dx=std::max(0.f,(dip(v.full.w)-b.w)/2);
                    float dy=std::max(0.f,(dip(v.full.h)-b.h)/2);
                    v.panX=std::clamp(panX+x-startX,-dx,dx);
                    v.panY=std::clamp(panY+y-startY,-dy,dy);
                    redraw();
                }
                break;
            case Act::Drag:
                cancelInput();
                transfer(Task::Drag);
                break;
            default:break;
        }
    }
    void release(float x,float y) {
        Hit saved=v.pressed;
        bool click=saved==at(x,y) && !v.dragging;
        cancelInput();
        if(click)act(saved);
        if(shown)hover(at(x,y));
        resumeRefresh();
    }
    void wheel(POINT p,int delta) {
        if(v.preview) {
            if(!v.preview->text()){
                v.zoomed=delta>0;
                v.panX=v.panY=0;
                redraw();
            }else SendMessageW(edit,WM_VSCROLL,delta>0?SB_LINEUP:SB_LINEDOWN,0);
            return;
        }
        float x=dip(p.x), y=dip(p.y);
        if(!v.g.selected.empty() && (y>=v.l.bottom(v.g) || keyDown(VK_SHIFT)))
            v.l.strip-=v.l.step*delta/WHEEL_DELTA;
        else v.l.scroll-=82.f*delta/WHEEL_DELTA;
        v.l.clamp(v.g);
        v.hover=at(x,y);
        redraw();
    }
    bool keyboard(MSG& m) {
        if(m.message!=WM_KEYDOWN || (m.hwnd!=window && m.hwnd!=edit))return false;
        bool ctrl=keyDown(VK_CONTROL);
        if(m.wParam==VK_ESCAPE){
            if(v.preview)back();else hide();
            return true;
        }
        if(m.hwnd==edit){
            if(ctrl && m.wParam=='A'){SendMessageW(edit,EM_SETSEL,0,-1);return true;}
            return false;
        }
        if(v.preview) {
            if(m.wParam==VK_RETURN)act({Act::Toggle});
            else if(m.wParam==VK_SPACE)act({Act::Zoom});
            else return false;
            return true;
        }
        if(ctrl && m.wParam=='A')act({Act::All});
        else if(ctrl && m.wParam=='C')act({Act::Copy});
        else if(m.wParam==VK_F5)act({Act::Refresh});
        else if(m.wParam==VK_PRIOR || m.wParam==VK_NEXT || m.wParam==VK_HOME || m.wParam==VK_END) {
            if(m.wParam==VK_HOME)v.l.scroll=0;
            else if(m.wParam==VK_END)v.l.scroll=v.l.maxScroll(v.g);
            else v.l.scroll+=v.l.gallery(v.g).h*(m.wParam==VK_PRIOR?-1.f:1.f);
            v.l.clamp(v.g);
            redraw();
        } else return false;
        return true;
    }
    void paint() noexcept {
        PAINTSTRUCT ps{};
        auto dc=BeginPaint(window,&ps);
        RECT rect{};
        GetClientRect(window,&rect);
        if(dc && rect.right>0 && rect.bottom>0 && shown) {
            try {
                v.render(rect.right,rect.bottom,dpi);
                BitBlt(dc,0,0,rect.right,rect.bottom,v.c.dc,0,0,SRCCOPY);
            } catch(...) {
                v.c.release();
                FillRect(dc,&rect,static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
                SetTextColor(dc,RGB(242,246,255));
                SetBkMode(dc,TRANSPARENT);
                DrawTextW(dc,L"Не удалось показать панель. Нажмите F5.",-1,&rect,
                          DT_CENTER|DT_VCENTER|DT_SINGLELINE);
            }
        }
        EndPaint(window,&ps);
    }
    void registerFallback() {
        if(fallback)return;
        fallback=RegisterHotKey(window,ShowId,MOD_CONTROL|MOD_SHIFT|MOD_NOREPEAT,VK_F8);
        if(fallback){
            KillTimer(window,RetryKey);
            SetPropW(window,L"ShotPanel.Fallback",HANDLE(1));
        }
    }
    void timer(UINT_PTR id) {
        if(id==Housekeeping) {
            if(!failed)worker.send({Task::Clean});
            return;
        }
        if(id==RetryKey){registerFallback();return;}
        KillTimer(window,id);
        if(id==Expire && !shown)purge();
        if(id==Changed)refresh();
        if(id==Status)say(L"");
        if(id==Reposition && shown)place();
    }
    void prepareStop() {
        closing=true;
        if(dialog)dialog->Close(HRESULT_FROM_WIN32(ERROR_CANCELLED));
        if(moving || draggingOut)SendMessageW(window,WM_CANCELMODE,0,0);
        cancelInput();
        hide(false);
    }
    LRESULT message(UINT msg,WPARAM wp,LPARAM lp) {
        switch(msg) {
        case WM_HOTKEY:if(wp==ShowId)toggle();return 0;
        case ToggleMsg:toggle();return 0;
        case StopMsg:
            if(WaitForSingleObject(stop,0)==WAIT_OBJECT_0)prepareStop();
            return 0;
        case ResultMsg:
            if(wp){
                failed=true;
                cancelJob();
                say(L"Загрузка недоступна. Перезапустите мод в Windhawk.",0);
            }else for(auto& r:worker.collect())complete(r);
            return 0;
        case WM_CLIPBOARDUPDATE:
            if(shown && !closing) {
                pendingRefresh=true;
                SetTimer(window,Changed,180,nullptr);
            }
            return 0;
        case WM_WTSSESSION_CHANGE:
            if(wp==WTS_SESSION_LOCK || wp==WTS_SESSION_LOGOFF ||
               wp==WTS_CONSOLE_DISCONNECT || wp==WTS_REMOTE_DISCONNECT) {
                hide(false);
                purge();
            }
            return 0;
        case WM_TIMER:timer(wp);return 0;
        case WM_CLOSE:hide();return 0;
        case WM_ERASEBKGND:return 1;
        case WM_PAINT:paint();return 0;
        case WM_DISPLAYCHANGE:case WM_DPICHANGED:
            if(!positioning && !moving && shown)SetTimer(window,Reposition,50,nullptr);
            return 0;
        case WM_SETTINGCHANGE:
            if(shown && wp==SPI_SETWORKAREA)SetTimer(window,Reposition,50,nullptr);
            break;
        case WM_ACTIVATE:
            if(LOWORD(wp)==WA_INACTIVE && shown && !(GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_TOPMOST))
                SetTimer(window,Reposition,50,nullptr);
            break;
        case WM_NCHITTEST:{
            auto p=client(lp);
            if(at(dip(p.x),dip(p.y)).action==Act::Title)return HTCAPTION;
            return HTCLIENT;
        }
        case WM_NCLBUTTONDBLCLK:return 0;
        case WM_ENTERSIZEMOVE:moving=true;return 0;
        case WM_EXITSIZEMOVE:
            moving=false;
            if(shown && !closing){placement.save(window);place();resumeRefresh();}
            return 0;
        case WM_NCMOUSEMOVE:if(wp==HTCAPTION)hover({Act::Title});break;
        case WM_CTLCOLORSTATIC:case WM_CTLCOLOREDIT:
            SetTextColor(reinterpret_cast<HDC>(wp),RGB(245,247,251));
            SetBkColor(reinterpret_cast<HDC>(wp),RGB(23,26,32));
            return reinterpret_cast<LRESULT>(editBackground);
        case WM_SETCURSOR:
            if(LOWORD(lp)==HTCLIENT) {
                auto a=v.hover.action;
                SetCursor(LoadCursorW(nullptr,a==Act::None || a==Act::Scroll?IDC_ARROW:
                                                 a==Act::Zoom && v.zoomed?IDC_SIZEALL:IDC_HAND));
                return TRUE;
            }
            break;
        case WM_MOUSEMOVE:motion(dip(GET_X_LPARAM(lp)),dip(GET_Y_LPARAM(lp)));return 0;
        case WM_MOUSELEAVE:tracking=false;hover({});return 0;
        case WM_MOUSEWHEEL:wheel(client(lp),GET_WHEEL_DELTA_WPARAM(wp));return 0;
        case WM_LBUTTONDOWN:press(dip(GET_X_LPARAM(lp)),dip(GET_Y_LPARAM(lp)));return 0;
        case WM_LBUTTONUP:release(dip(GET_X_LPARAM(lp)),dip(GET_Y_LPARAM(lp)));return 0;
        case WM_RBUTTONUP:
            if(v.preview)back();
            else preview(entry(at(dip(GET_X_LPARAM(lp)),dip(GET_Y_LPARAM(lp)))));
            return 0;
        case WM_CAPTURECHANGED:v.pressed={};v.dragging=false;resumeRefresh();return 0;
        case WM_CANCELMODE:cancelInput();break;
        }
        return DefWindowProcW(window,msg,wp,lp);
    }
    static LRESULT CALLBACK proc(HWND h,UINT msg,WPARAM wp,LPARAM lp) noexcept {
        auto self=reinterpret_cast<Ui*>(GetWindowLongPtrW(h,GWLP_USERDATA));
        if(msg==WM_NCCREATE) {
            self=static_cast<Ui*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            self->window=h;
            SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
        }
        if(!self)return DefWindowProcW(h,msg,wp,lp);
        try{return self->message(msg,wp,lp);}
        catch(...){
            self->cancelInput();
            self->cancelJob();
            self->v.c.release();
            if(self->shown)InvalidateRect(h,nullptr,FALSE);
            return 0;
        }
    }


    bool registered{};
    void create(HINSTANCE owner,HANDLE quit) {
        module=owner;
        stop=quit;
        placement.load();
        WNDCLASSEXW wc{sizeof(wc)};
        wc.hInstance=module;
        wc.lpfnWndProc=proc;
        wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
        wc.lpszClassName=ClassName;
        if(!RegisterClassExW(&wc))winrt::throw_last_error();
        registered=true;
        HWND h=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW,ClassName,WindowTitle,
                               WS_POPUP|WS_CLIPCHILDREN,0,0,PanelW,PanelH,nullptr,nullptr,module,this);
        if(!h){window=nullptr;winrt::throw_last_error();}
        int rounded=2;
        DwmSetWindowAttribute(window,33,&rounded,sizeof(rounded));
        editBackground=CreateSolidBrush(RGB(23,26,32));
        edit=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_VSCROLL|ES_MULTILINE|ES_READONLY|ES_AUTOVSCROLL|
                             ES_NOHIDESEL,0,0,1,1,window,nullptr,module,nullptr);
        if(!edit || !editBackground)winrt::throw_last_error();
        SendMessageW(edit,EM_SETLIMITTEXT,16*1024*1024,0);
#ifndef SHOTPANEL_TEST
        worker.start(window);
        v.canWinV=enabled && shortcut.start(window,module);
        if(v.canWinV)SetPropW(window,L"ShotPanel.WinV",HANDLE(1));
        registerFallback();
        if(!fallback)SetTimer(window,RetryKey,5000,nullptr);
        listening=AddClipboardFormatListener(window);
        sessions=WTSRegisterSessionNotification(window,NOTIFY_FOR_THIS_SESSION);
        SetTimer(window,Housekeeping,60*60*1000,nullptr);
        SetPropW(window,L"ShotPanel.Ready",HANDLE(1));
#endif
    }
    void close() noexcept {
        closing=true;
        shortcut.end();
        if(window){
            if(fallback)UnregisterHotKey(window,ShowId);
            if(listening)RemoveClipboardFormatListener(window);
            if(sessions)WTSUnRegisterSessionNotification(window);
            for(auto p:{L"ShotPanel.Ready",L"ShotPanel.WinV",L"ShotPanel.Fallback"})RemovePropW(window,p);
        }
        worker.shutdown();
        if(window){DestroyWindow(window);window=nullptr;}
        if(registered){UnregisterClassW(ClassName,module);registered=false;}
        if(font){DeleteObject(font);font=nullptr;}
        if(editBackground){DeleteObject(editBackground);editBackground=nullptr;}
    }
    ~Ui(){close();}
    void loop() {
        for(;;) {
            if(MsgWaitForMultipleObjectsEx(1,&stop,INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE)
                    !=WAIT_OBJECT_0+1)break;
            MSG m{};
            while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){
                if(m.message==WM_QUIT || WaitForSingleObject(stop,0)==WAIT_OBJECT_0)return;
                if(!keyboard(m)){TranslateMessage(&m);DispatchMessageW(&m);}
            }
        }
    }
};

#ifndef SHOTPANEL_TEST
// Keep all window and COM objects on their owning thread. No per-process
// shell callbacks or retained WinRT delegates survive the mod's unload.
struct Runtime {
    HINSTANCE module{};
    UniqueHandle quit{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
    std::atomic<HWND> window{};
    std::thread thread;
    bool enabled{};
    UINT minutes{};
    void start() {
        if(!quit.value || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|
               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(&Ui::proc),&module))
            winrt::throw_last_error();
        enabled=Wh_GetIntSetting(L"replaceWinV")!=0;
        minutes=std::clamp(Wh_GetIntSetting(L"cacheMinutes"),0,30);
        thread=std::thread([this]{
            // The desktop process can start before its taskbar exists.
            for(unsigned n=0;;++n){
                auto shell=FindWindowW(L"Shell_TrayWnd",nullptr);
                if(shell){
                    DWORD pid{};
                    GetWindowThreadProcessId(shell,&pid);
                    if(pid!=GetCurrentProcessId())return;
                    break;
                }
                if(n>=600 || WaitForSingleObject(quit.value,100)!=WAIT_TIMEOUT)return;
            }
            SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
            if(FAILED(OleInitialize(nullptr)))return;
            try {
                Ui ui;
                ui.enabled=enabled;
                ui.cacheMinutes=minutes;
                ui.create(module,quit.value);
                window.store(ui.window);
                ui.loop();
                window.store(nullptr);
            } catch(...) {
                window.store(nullptr);
                Wh_Log(L"Unable to start the ShotPanel flyout");
            }
            OleUninitialize();
        });
    }
    void shutdown() {
        SetEvent(quit.value);
        if(HWND h=window.load())PostMessageW(h,StopMsg,0,0);
        if(thread.joinable())thread.join();
    }
    ~Runtime(){shutdown();}
};
static Runtime* runtime{};
#endif
} // namespace shotpanel

#ifndef SHOTPANEL_TEST
BOOL Wh_ModInit() {
    try {
        auto app=std::make_unique<shotpanel::Runtime>();
        app->start();
        shotpanel::runtime=app.release();
        return TRUE;
    } catch(...) {return FALSE;}
}
void Wh_ModBeforeUninit() {
    if(shotpanel::runtime)shotpanel::runtime->shutdown();
}
void Wh_ModUninit() {
    delete std::exchange(shotpanel::runtime,nullptr);
}
BOOL Wh_ModSettingsChanged(BOOL* reload) {
    *reload=TRUE;
    return TRUE;
}
#endif
