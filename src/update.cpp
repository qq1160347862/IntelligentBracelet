#include "update.h"
#include "update_package.h"
#include "version.h"
#include <atomic>
#include <cstddef>
#include <cstring>
#include <mutex>

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace ib::update {
namespace {
constexpr uint64_t workshopId = 3867049601ULL;
std::atomic<Tip> notice{Tip::Count};
std::mutex gate;

bool missing(const std::wstring& path) noexcept {
    return GetFileAttributesW(path.c_str())==INVALID_FILE_ATTRIBUTES && GetLastError()==ERROR_FILE_NOT_FOUND;
}
bool directory(const std::wstring& path) {
    DWORD a=GetFileAttributesW(path.c_str());
    return a!=INVALID_FILE_ATTRIBUTES && (a&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))==FILE_ATTRIBUTE_DIRECTORY;
}

// Pin the exact file throughout hashing and rename. Neither a reopened path
// nor an existing destination may replace it during the operation.
class File {
    HANDLE h=INVALID_HANDLE_VALUE;
public:
    File()=default;
    File(const File&)=delete;
    File& operator=(const File&)=delete;
    void swap(File& other) noexcept { std::swap(h,other.h); }
    ~File() { close(); }
    void close() noexcept {
        if(h!=INVALID_HANDLE_VALUE) CloseHandle(h);
        h=INVALID_HANDLE_VALUE;
    }
    bool open(const std::wstring& path,bool create=false,bool modify=true) noexcept {
        close();
        h=CreateFileW(path.c_str(), GENERIC_READ|(modify?DELETE:0)|(create?GENERIC_WRITE:0),
                      FILE_SHARE_READ,nullptr,create?CREATE_NEW:OPEN_EXISTING,
                      FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(h==INVALID_HANDLE_VALUE) return false;
        BY_HANDLE_FILE_INFORMATION info{};
        if(!GetFileInformationByHandle(h,&info) || info.nNumberOfLinks!=1 ||
           (info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)) ||
           GetFileType(h)!=FILE_TYPE_DISK) {
            close();
            return false;
        }
        return true;
    }
    bool write(const void* data,DWORD bytes) const noexcept {
        DWORD n=0;
        return WriteFile(h,data,bytes,&n,nullptr) && n==bytes && FlushFileBuffers(h);
    }
    bool read(void* data,DWORD bytes) const noexcept {
        LARGE_INTEGER size{};
        DWORD n=0;
        return GetFileSizeEx(h,&size) && size.QuadPart==bytes && ReadFile(h,data,bytes,&n,nullptr) && n==bytes;
    }
    bool matches(const Digest& expected) const noexcept {
        Digest d{};
        return HandleHash(h,d) && d==expected;
    }
    bool remove() noexcept {
        FILE_DISPOSITION_INFO info{TRUE};
        bool ok=SetFileInformationByHandle(h,FileDispositionInfo,&info,sizeof(info))!=FALSE;
        close();
        return ok;
    }
    bool move(const std::wstring& path) const noexcept {
        // No allocation, shell commands, cross-volume copies or overwrite
        // between the two renames. Keep both handles open until committed.
        alignas(FILE_RENAME_INFO) unsigned char storage[sizeof(FILE_RENAME_INFO)+1024*sizeof(wchar_t)]{};
        if(path.size()>=1024) return false;
        auto& info=*reinterpret_cast<FILE_RENAME_INFO*>(storage);
        info.FileNameLength=static_cast<DWORD>(path.size()*sizeof(wchar_t));
        std::memcpy(info.FileName,path.c_str(),info.FileNameLength);
        return SetFileInformationByHandle(h,FileRenameInfo,&info,sizeof(storage))!=FALSE;
    }
};

struct Record {
    uint32_t magic=0x31554249, previous=0, target=0;
    Digest oldHash{}, newHash{}, checksum{};
    bool seal() noexcept { return BytesHash(this,offsetof(Record,checksum),checksum); }
    bool valid() const noexcept {
        Digest sum{};
        return magic==0x31554249 && previous && previous<target && oldHash!=newHash &&
               BytesHash(this,offsetof(Record,checksum),sum) && sum==checksum;
    }
};
static_assert(sizeof(Record)==108);
struct Paths {
    std::wstring dll, old, staged, pending, trying, good, package, root;

    bool init() {
        wchar_t path[1024]{};
        const DWORD n=GetModuleFileNameW(reinterpret_cast<HMODULE>(&__ImageBase),path,1024);
        const std::wstring suffix=L"\\bin\\neko\\plugins\\IntelligentBracelet.dll";
        if(n<=suffix.size() || n>=1000 || _wcsicmp(path+n-suffix.size(),suffix.c_str())) return false;
        root.assign(path,n-suffix.size());
        if(root.size()<3 || root[1]!=L':' || !directory(root) || !directory(root+L"\\bin") ||
           !directory(root+L"\\bin\\neko") || !directory(root+L"\\bin\\neko\\plugins")) return false;
        const auto base=root+L"\\left4dead2\\addons\\workshop\\";
#ifdef IB_UPDATE_LAB
        File marker;
        if(!marker.open(root+L"\\.ib-update-lab",false,false)) return false;
        package=base+L"IntelligentBracelet.local.zip";
#else
        const DWORD len=GetModuleFileNameW(nullptr,path,1024);
        if(!len || len>=1024 || _wcsicmp(path,(root+L"\\left4dead2.exe").c_str())) return false;
        package=base+std::to_wstring(workshopId)+L".vpk";
#endif
        dll=root+suffix;
        old=dll+L".old"; staged=dll+L".new";
        pending=dll+L".pending"; trying=dll+L".trying"; good=dll+L".good";
        return true;
    }
    bool localWorkshop() const {
        return directory(root+L"\\left4dead2") && directory(root+L"\\left4dead2\\addons") &&
               directory(root+L"\\left4dead2\\addons\\workshop");
    }
};

Caption message(PackageResult r) {
    switch(r) {
        case PackageResult::Missing: return Caption{"未找到订阅包", "Workshop package not found"};
        case PackageResult::Io: return Caption{"更新包被占用或不可读", "Package busy or unreadable"};
        case PackageResult::Signature: return Caption{"签名验证失败", "Signature verification failed"};
        case PackageResult::Integrity: return Caption{"内容校验失败", "Integrity check failed"};
        case PackageResult::Incompatible: return Caption{"版本或平台不匹配", "Version or platform mismatch"};
        case PackageResult::Disabled: return Caption{"未配置签名公钥", "No signing key configured"};
        default: return Caption{"更新包格式无效", "Invalid package format"};
    }
}

enum class Swap { Ok, Unchanged, Restored, Stranded };
Swap swapFiles(File& current,File& replacement,const std::wstring& save,const std::wstring& target) noexcept {
    bool fail=false;
#ifdef IB_UPDATE_LAB
    wchar_t v[2]{};
    fail=GetEnvironmentVariableW(L"IB_LAB_FAIL_PROMOTE",v,2)==1 && v[0]==L'1';
#endif
    if(!current.move(save)) return Swap::Unchanged;
    if(!fail && replacement.move(target)) return Swap::Ok;
    if(current.move(target)) return Swap::Restored;
    return Swap::Stranded;
}

class Controller {
    Paths p;
    UpdateMenuState state;
    Caption status=UpdateMenuState::initial;
    UpdateMenuState snapshot() const {
        auto view=state;
        const bool english=EnglishActive();
        if(started && !TrustedKey()) {
            const auto id=std::to_string(workshopId);
            view.status=english?"Workshop "+id+" disabled":"工坊 "+id+" 未启用";
        } else view.status=status.get(english);
        return view;
    }
    bool started=false, blocked=true, trial=false, recovered=false;
    Digest current{}, offered{};
    uint32_t available=0;
    Record history{};
    File trialFile;
    void clearOffer() {
        ++state.generation;
        state.canInstall=false;
        state.available.clear();
        available=0;
    }
    void stop(Caption text,Tip t=Tip::UpdateError) {
        blocked=true;
        clearOffer();
        state.canRollback=false;
        status=text;
        notice=t;
    }
    void conflict() { stop(Caption{"更新文件不一致，请检查备份", "Update conflict. Check backup"}); }
    bool validPair(const Record& record, File& old) const {
        return record.valid() && record.target==kBuild && record.newHash==current &&
               old.open(p.old) && old.matches(record.oldHash);
    }
    bool checkBackup(File& meta, File& old) const {
        Record r{};
        return meta.open(p.good) && meta.read(&r,sizeof(r)) && validPair(r,old) &&
               r.checksum==history.checksum;
    }

    void restore(File& old,bool automatic) {
        File active;
        if(!missing(p.staged) || !active.open(p.dll) || !active.matches(current)) return conflict();
        switch(swapFiles(active,old,p.staged,p.dll)) {
            case Swap::Ok:
                // The mapped image now occupies .new. The previous version
                // verifies the journal and removes it after the next restart.
                return stop(automatic?Caption{"上次启动中断，已回滚，请重启", "Startup failed. Rolled back. Restart game"}:Caption{"已回滚，请重启游戏", "Rolled back. Restart game"},Tip::Restart);
            case Swap::Stranded: return stop(Caption{"回滚中断，请退出后恢复 .old", "Rollback failed. Exit and restore .old"});
            default: return stop(Caption{"回滚受阻，原文件保留", "Rollback blocked. Original kept"});
        }
    }

    void recover() {
        const bool pending=!missing(p.pending), trying=!missing(p.trying), good=!missing(p.good);
        if(!pending && !trying && !good) {
            if(!missing(p.old) || !missing(p.staged)) conflict();
            return;
        }
        if(int(pending)+int(trying)+int(good)!=1) return conflict();
        const auto& path=pending?p.pending:(trying?p.trying:p.good);
        File meta,old;
        Record r{};
        if(!meta.open(path) || !meta.read(&r,sizeof(r)) || !r.valid()) return conflict();
        if(r.previous==kBuild && current==r.oldHash && missing(p.old)) {
            // Completed rollback or pre-rename interruption. Never remove
            // unknown files, even when their suffix looks familiar.
            if(!missing(p.staged)) {
                File stale;
                if(!stale.open(p.staged) || !stale.matches(r.newHash) || !stale.remove()) return conflict();
            }
            if(!meta.remove()) return conflict();
            recovered=true;
            status=Caption{"已恢复上一版", "Previous version restored"};
            return;
        }
        if(!missing(p.staged) || !validPair(r,old)) return conflict();
        history=r;
        if(trying) return restore(old,true);
        if(pending) {
            if(!meta.move(p.trying)) return stop(Caption{"无法记录启动进度", "Cannot record startup progress"});
            // Retain an exclusive mutation handle during the trial. A second
            // instance cannot mistake this live startup for an earlier crash.
            meta.swap(trialFile);
            trial=true;
            status=Caption{"新版启动验证中", "Verifying new version on startup"};
        } else {
            status=Caption{"已保留上一版", "Previous version kept"};
            state.canRollback=true;
        }
    }

    PackageResult read(Package& pkg) const {
        if(!p.localWorkshop()) return PackageResult::Missing;
        return ReadPackage(p.package.c_str(),pkg);
    }
    void check(bool automatic) {
        clearOffer();
        Package pkg;
        auto result=read(pkg);
        if(result!=PackageResult::Ok) {
            status=message(result);
            if(!automatic || result!=PackageResult::Missing) notice=Tip::UpdateError;
            return;
        }
        if(pkg.build<=kBuild || pkg.digest==current) {
            status=pkg.build<kBuild?Caption{"已忽略旧版更新包", "Older package ignored"}:Caption{"已是当前版本", "Up to date"};
            return;
        }
        if(trial) return;
        offered=pkg.digest;
        available=pkg.build;
        state.available=pkg.version+"  #"+std::to_string(pkg.build);
        state.canInstall=true;
        status=Caption{"签名已验证，可安装", "Signature verified. Ready to install"};
        if(automatic) notice=Tip::UpdateFound;
    }

    void install() {
        Package pkg;
        auto result=read(pkg);
        const bool same=pkg.build==available && pkg.build>kBuild && pkg.digest==offered;
        clearOffer();
        if(result!=PackageResult::Ok || !same) {
            status=result==PackageResult::Ok?Caption{"包已变化，请重新检查", "Package changed. Check again"}:message(result);
            notice=Tip::UpdateError;
            return;
        }
        Record r;
        r.previous=kBuild; r.target=pkg.build; r.oldHash=current; r.newHash=pkg.digest;
        File active,stage,meta,prior,priorMeta;
        if(!r.seal() || !missing(p.pending) || !missing(p.trying) || !missing(p.staged) ||
           (!state.canRollback && (!missing(p.old) || !missing(p.good)))) return conflict();
        if(!active.open(p.dll)) {
            status=Caption{"插件被占用或无写入权限", "Plugin busy or write access denied"};
            notice=Tip::UpdateError;
            return;
        }
        if(!active.matches(current) || (state.canRollback && !checkBackup(priorMeta,prior))) return conflict();
        if(!stage.open(p.staged,true)) return stop(Caption{"无法新建临时文件", "Cannot create temporary file"});
        if(!stage.write(pkg.dll.data(),static_cast<DWORD>(pkg.dll.size())) || !stage.matches(pkg.digest)) {
            stage.remove();
            return stop(Caption{"写入或回读失败，已取消", "Write or readback failed. Canceled"});
        }
        if(!meta.open(p.pending,true)) {
            stage.remove();
            return stop(Caption{"无法新建更新记录", "Cannot create update record"});
        }
        if(!meta.write(&r,sizeof(r))) {
            stage.remove(); meta.remove();
            return stop(Caption{"无法保存更新记录", "Cannot save update record"});
        }
        // Retire a previous backup only after the new package and record
        // have been flushed and the running image has been pinned.
        if(state.canRollback && (!prior.remove() || !priorMeta.remove())) {
            stage.remove(); meta.remove();
            return stop(Caption{"无法轮换上一版，已取消", "Cannot rotate backup. Canceled"});
        }
        switch(swapFiles(active,stage,p.old,p.dll)) {
            case Swap::Ok: return stop(Caption{"已安装，请重启游戏", "Installed. Restart game"},Tip::Restart);
            case Swap::Stranded: return stop(Caption{"安装中断，请退出后恢复 .old", "Install failed. Exit and restore .old"});
            default:
                stage.remove(); meta.remove();
                return stop(Caption{"替换失败，已保留原版", "Replacement failed. Original kept"});
        }
    }
    bool checkAfterTrial=false;
public:
    void begin(bool automatic) {
        if(started) return;
        started=true;
        // Never probe the workshop until the trust anchor and host path are known.
        if(!TrustedKey()) return;
        if(!p.init()) {status=Caption{"不支持此安装路径", "Unsupported install path"}; return;}
        if(!FileHash(p.dll.c_str(),current)) return stop(Caption{"无法读取当前插件", "Cannot read current plugin"});
        blocked=false;
        status=Caption{"等待手动检查", "Waiting for manual check"};
        recover();
        if(blocked || !automatic || recovered) return;
        if(trial) checkAfterTrial=true;
        else check(true);
    }
    void ready() {
        if(!trial || blocked) return;
        trial=false;
        const bool ok=trialFile.move(p.good);
        trialFile.close();
        if(!ok) return stop(Caption{"启动验证记录受阻", "Cannot save startup verification"});
        ++state.generation;
        state.canRollback=true;
        status=Caption{"启动验证通过，可回滚", "Startup verified. Rollback available"};
        if(checkAfterTrial) check(true);
    }
    UpdateMenuState menu(UpdateAction action,uint64_t generation) {
        if(blocked || trial || action==UpdateAction::Query) return snapshot();
        if(action==UpdateAction::Check) check(false);
        else if(generation==state.generation) {
            if(action==UpdateAction::Install && state.canInstall) install();
            else if(action==UpdateAction::Rollback && state.canRollback) {
                File meta,old;
                if(checkBackup(meta,old)) restore(old,false);
                else conflict();
            }
        }
        return snapshot();
    }
    void failed() noexcept {
        blocked=true;
        state.canInstall=state.canRollback=false;
        state.available.clear();
        notice=Tip::UpdateError;
        status=Caption{"更新异常，已停止操作", "Update failed. Operation stopped"};
    }
};
Controller controller;
} // namespace

void Begin(bool autoCheck) noexcept {
    std::lock_guard lock(gate);
    try { controller.begin(autoCheck); } catch(...) { controller.failed(); }
}
void DeviceReady() noexcept {
    std::lock_guard lock(gate);
    try { controller.ready(); } catch(...) { controller.failed(); }
}
UpdateMenuState MenuAction(UpdateAction action,uint64_t generation) {
    std::lock_guard lock(gate);
    try { return controller.menu(action,generation); }
    catch(...) { controller.failed(); throw; }
}
Tip TakeNotice() noexcept {
    if(notice.load(std::memory_order_relaxed)==Tip::Count) return Tip::Count;
    return notice.exchange(Tip::Count);
}
} // namespace ib::update
