// Copyright 2026 The Chromium Authors and Daniel Yepez Garces
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/help/version_updater.h"

#include <windows.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <winhttp.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "winhttp.lib")

#include "base/base_paths.h"
#include "base/file_version_info.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/path_service.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/threading/platform_thread.h"
#include "base/time/time.h"
#include "base/values.h"
#include "base/version.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/first_run/upgrade_util.h"
#include "chrome/browser/upgrade_detector/build_state.h"
#include "chrome/installer/util/install_util.h"
#include "chrome/installer/util/util_constants.h"
#include "components/version_info/version_info.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/web_contents.h"

namespace {

constexpr wchar_t kUserAgent[] = L"Selenium-Browser-Updater/2.0";
constexpr wchar_t kManifestUrl[] =
    L"https://update.dyepezg.dev/dl/selenium/version.json";
constexpr wchar_t kUpdaterMutexName[] = L"Local\\SeleniumBrowserUpdaterMutex";

struct UpdateCheckResult {
  VersionUpdater::Status status = VersionUpdater::UPDATED;
  int progress = 0;
  std::string version;
  int64_t update_size = 0;
  std::u16string message;
};

using ProgressReporter =
    base::RepeatingCallback<void(int progress,
                                 const std::string& version,
                                 int64_t update_size)>;

bool IsOfflineWinHttpError(DWORD err) {
  switch (err) {
    case ERROR_WINHTTP_NAME_NOT_RESOLVED:
    case ERROR_WINHTTP_CANNOT_CONNECT:
    case ERROR_WINHTTP_TIMEOUT:
    case ERROR_WINHTTP_CONNECTION_ERROR:
      return true;
    default:
      return false;
  }
}

struct ScopedWinHttp {
  explicit ScopedWinHttp(HINTERNET handle = nullptr) : h(handle) {}
  ~ScopedWinHttp() {
    if (h) {
      ::WinHttpCloseHandle(h);
    }
  }
  ScopedWinHttp(const ScopedWinHttp&) = delete;
  ScopedWinHttp& operator=(const ScopedWinHttp&) = delete;
  HINTERNET h;
};

struct ScopedWinHandle {
  explicit ScopedWinHandle(HANDLE handle = INVALID_HANDLE_VALUE) : h(handle) {}
  ~ScopedWinHandle() {
    Reset();
  }
  void Reset(HANDLE new_handle = INVALID_HANDLE_VALUE) {
    if (h != INVALID_HANDLE_VALUE && h != nullptr) {
      ::CloseHandle(h);
    }
    h = new_handle;
  }
  ScopedWinHandle(const ScopedWinHandle&) = delete;
  ScopedWinHandle& operator=(const ScopedWinHandle&) = delete;
  HANDLE h;
};

struct ScopedUpdaterMutex {
  HANDLE mutex = nullptr;
  bool locked = false;

  explicit ScopedUpdaterMutex(DWORD timeout_ms) {
    mutex = ::CreateMutexW(nullptr, FALSE, kUpdaterMutexName);
    if (mutex) {
      const DWORD wait_res = ::WaitForSingleObject(mutex, timeout_ms);
      locked = (wait_res == WAIT_OBJECT_0 || wait_res == WAIT_ABANDONED);
    }
  }
  ~ScopedUpdaterMutex() {
    if (mutex) {
      if (locked) {
        ::ReleaseMutex(mutex);
      }
      ::CloseHandle(mutex);
    }
  }
};

struct ScopedBCryptAlg {
  BCRYPT_ALG_HANDLE h = nullptr;
  ~ScopedBCryptAlg() {
    if (h) {
      ::BCryptCloseAlgorithmProvider(h, 0);
    }
  }
};

struct ScopedBCryptHash {
  BCRYPT_HASH_HANDLE h = nullptr;
  ~ScopedBCryptHash() {
    if (h) {
      ::BCryptDestroyHash(h);
    }
  }
};

std::optional<base::Version> DetectStagedPendingVersion() {
  if (!upgrade_util::IsUpdatePendingRestart()) {
    return std::nullopt;
  }

  base::FilePath exe_dir;
  if (base::PathService::Get(base::DIR_EXE, &exe_dir)) {
    const base::FilePath new_exe = exe_dir.Append(installer::kChromeNewExe);
    std::unique_ptr<FileVersionInfo> info =
        FileVersionInfo::CreateFileVersionInfo(new_exe);
    if (info) {
      base::Version file_ver(base::UTF16ToASCII(info->product_version()));
      if (file_ver.IsValid()) {
        return file_ver;
      }
    }
  }

  base::Version reg_ver =
      InstallUtil::GetChromeVersion(!InstallUtil::IsPerUserInstall());
  if (reg_ver.IsValid()) {
    return reg_ver;
  }
  return version_info::GetVersion();
}

bool OpenWinHttpRequest(const std::wstring& url,
                        bool bypass_cache,
                        ScopedWinHttp& session,
                        ScopedWinHttp& connect,
                        ScopedWinHttp& request,
                        DWORD& out_status_code,
                        DWORD& out_winhttp_error) {
  out_status_code = 0;
  out_winhttp_error = 0;

  URL_COMPONENTS components = {};
  components.dwStructSize = sizeof(components);
  std::vector<wchar_t> host(256, L'\0');
  std::vector<wchar_t> path(2048, L'\0');
  components.lpszHostName = host.data();
  components.dwHostNameLength = static_cast<DWORD>(host.size());
  components.lpszUrlPath = path.data();
  components.dwUrlPathLength = static_cast<DWORD>(path.size());

  if (!::WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.size()), 0,
                         &components)) {
    out_winhttp_error = ::GetLastError();
    return false;
  }

  session.h = ::WinHttpOpen(kUserAgent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!session.h) {
    session.h = ::WinHttpOpen(kUserAgent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  }
  if (!session.h) {
    out_winhttp_error = ::GetLastError();
    return false;
  }

  ::WinHttpSetTimeouts(session.h, 8000, 10000, 15000, 30000);

  connect.h = ::WinHttpConnect(session.h, host.data(), components.nPort, 0);
  if (!connect.h) {
    out_winhttp_error = ::GetLastError();
    return false;
  }

  DWORD flags =
      (components.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
  if (bypass_cache) {
    flags |= WINHTTP_FLAG_REFRESH;
  }
  request.h = ::WinHttpOpenRequest(connect.h, L"GET", path.data(), nullptr,
                                   WINHTTP_NO_REFERER,
                                   WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
  if (!request.h) {
    out_winhttp_error = ::GetLastError();
    return false;
  }

  DWORD redirect_policy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
  ::WinHttpSetOption(request.h, WINHTTP_OPTION_REDIRECT_POLICY,
                     &redirect_policy, sizeof(redirect_policy));

  if (!::WinHttpSendRequest(request.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
      !::WinHttpReceiveResponse(request.h, nullptr)) {
    out_winhttp_error = ::GetLastError();
    return false;
  }

  DWORD size = sizeof(out_status_code);
  ::WinHttpQueryHeaders(
      request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
      WINHTTP_HEADER_NAME_BY_INDEX, &out_status_code, &size,
      WINHTTP_NO_HEADER_INDEX);
  return true;
}

bool DownloadAndVerifyInstallerAttempt(
    const std::wstring& download_url,
    const std::string& version_str,
    int64_t manifest_size,
    const std::string& expected_sha256,
    const std::shared_ptr<std::atomic<bool>>& cancelled,
    const ProgressReporter& progress_cb,
    base::FilePath& out_installer_path,
    VersionUpdater::Status& out_error_status,
    std::u16string& out_error_message) {
  ScopedWinHttp session, connect, request;
  DWORD http_status = 0;
  DWORD winhttp_err = 0;
  if (!OpenWinHttpRequest(download_url, /*bypass_cache=*/false, session,
                          connect, request, http_status, winhttp_err)) {
    out_error_status = IsOfflineWinHttpError(winhttp_err)
                           ? VersionUpdater::FAILED_OFFLINE
                           : VersionUpdater::FAILED_DOWNLOAD;
    out_error_message = u"Network error while downloading update.";
    return false;
  }
  if (http_status >= 400) {
    out_error_status = VersionUpdater::FAILED_HTTP;
    out_error_message =
        u"HTTP error " + base::NumberToString16(http_status) + u".";
    return false;
  }

  int64_t expected_size = manifest_size;
  int64_t server_content_length = 0;
  DWORD64 content_length = 0;
  DWORD len_size = sizeof(content_length);
  if (::WinHttpQueryHeaders(
          request.h,
          WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER64,
          WINHTTP_HEADER_NAME_BY_INDEX, &content_length, &len_size,
          WINHTTP_NO_HEADER_INDEX) &&
      content_length > 0) {
    server_content_length = static_cast<int64_t>(content_length);
    expected_size = server_content_length;
  }

  base::FilePath temp_root;
  if (!base::GetTempDir(&temp_root)) {
    out_error_status = VersionUpdater::FAILED_DOWNLOAD;
    out_error_message = u"Failed to resolve temp directory.";
    return false;
  }

  const base::FilePath update_dir = temp_root.Append(L"SeleniumUpdate");
  base::CreateDirectory(update_dir);

  // Best-effort cleanup of stale installer files from previous updates.
  base::FileEnumerator stale_files(update_dir, /*recursive=*/false,
                                   base::FileEnumerator::FILES);
  for (base::FilePath f = stale_files.Next(); !f.empty();
       f = stale_files.Next()) {
    ::DeleteFileW(f.value().c_str());
  }

  const std::wstring base_name =
      L"selenium_" + base::UTF8ToWide(version_str) + L"_" +
      base::NumberToWString(::GetCurrentProcessId()) + L"_installer";
  const base::FilePath part_path = update_dir.Append(base_name + L".exe.part");
  out_installer_path = update_dir.Append(base_name + L".exe");

  ScopedWinHandle file(::CreateFileW(
      part_path.value().c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
      FILE_ATTRIBUTE_NORMAL, nullptr));
  if (file.h == INVALID_HANDLE_VALUE) {
    out_error_status = VersionUpdater::FAILED_DOWNLOAD;
    out_error_message = u"Failed to create temporary installer file.";
    return false;
  }

  ScopedBCryptAlg alg;
  ScopedBCryptHash hash;
  DWORD hash_obj_len = 0;
  DWORD data_len = 0;
  std::vector<uint8_t> hash_obj;
  if (!expected_sha256.empty()) {
    if (::BCryptOpenAlgorithmProvider(&alg.h, BCRYPT_SHA256_ALGORITHM, nullptr,
                                      0) != 0 ||
        ::BCryptGetProperty(alg.h, BCRYPT_OBJECT_LENGTH,
                            reinterpret_cast<PUCHAR>(&hash_obj_len),
                            sizeof(hash_obj_len), &data_len, 0) != 0) {
      file.Reset();
      ::DeleteFileW(part_path.value().c_str());
      out_error_status = VersionUpdater::FAILED_DOWNLOAD;
      out_error_message = u"Failed to initialize SHA-256 verification.";
      return false;
    }
    hash_obj.resize(hash_obj_len);
    if (::BCryptCreateHash(alg.h, &hash.h, hash_obj.data(), hash_obj_len,
                           nullptr, 0, 0) != 0) {
      file.Reset();
      ::DeleteFileW(part_path.value().c_str());
      out_error_status = VersionUpdater::FAILED_DOWNLOAD;
      out_error_message = u"Failed to create SHA-256 hash.";
      return false;
    }
  }

  std::vector<uint8_t> buffer(64 * 1024);
  int64_t total_downloaded = 0;
  int last_reported_pct = -1;
  bool valid_pe_header = false;

  for (;;) {
    if (cancelled->load(std::memory_order_relaxed)) {
      file.Reset();
      ::DeleteFileW(part_path.value().c_str());
      out_error_status = VersionUpdater::FAILED_DOWNLOAD;
      return false;
    }

    DWORD bytes_read = 0;
    if (!::WinHttpReadData(request.h, buffer.data(),
                           static_cast<DWORD>(buffer.size()), &bytes_read)) {
      winhttp_err = ::GetLastError();
      file.Reset();
      ::DeleteFileW(part_path.value().c_str());
      out_error_status = IsOfflineWinHttpError(winhttp_err)
                             ? VersionUpdater::FAILED_OFFLINE
                             : VersionUpdater::FAILED_DOWNLOAD;
      out_error_message = u"Interrupted while downloading update.";
      return false;
    }
    if (bytes_read == 0) {
      break;
    }

    if (total_downloaded == 0 && bytes_read >= 2) {
      valid_pe_header = (buffer.at(0) == 'M' && buffer.at(1) == 'Z');
    }

    DWORD bytes_written = 0;
    if (!::WriteFile(file.h, buffer.data(), bytes_read, &bytes_written,
                     nullptr) ||
        bytes_written != bytes_read) {
      file.Reset();
      ::DeleteFileW(part_path.value().c_str());
      out_error_status = VersionUpdater::FAILED_DOWNLOAD;
      out_error_message = u"Failed writing update to disk.";
      return false;
    }

    if (hash.h) {
      ::BCryptHashData(hash.h, buffer.data(), bytes_read, 0);
    }

    total_downloaded += bytes_read;
    if (expected_size > 0) {
      int pct = static_cast<int>(
          std::min<int64_t>(90, (total_downloaded * 90) / expected_size));
      if (pct != last_reported_pct) {
        last_reported_pct = pct;
        progress_cb.Run(pct, version_str, expected_size);
      }
    }
  }

  ::FlushFileBuffers(file.h);
  file.Reset();

  if (total_downloaded < 1024 || !valid_pe_header ||
      (server_content_length > 0 &&
       total_downloaded != server_content_length)) {
    ::DeleteFileW(part_path.value().c_str());
    out_error_status = VersionUpdater::FAILED_DOWNLOAD;
    out_error_message = u"Downloaded installer is incomplete or corrupted.";
    return false;
  }

  if (hash.h) {
    std::vector<uint8_t> digest(32, 0);
    if (::BCryptFinishHash(hash.h, digest.data(),
                           static_cast<ULONG>(digest.size()), 0) != 0) {
      ::DeleteFileW(part_path.value().c_str());
      out_error_status = VersionUpdater::FAILED_DOWNLOAD;
      out_error_message = u"Failed computing SHA-256 checksum.";
      return false;
    }
    const std::string actual_sha = base::ToLowerASCII(base::HexEncode(digest));
    if (actual_sha != base::ToLowerASCII(expected_sha256)) {
      ::DeleteFileW(part_path.value().c_str());
      out_error_status = VersionUpdater::FAILED_DOWNLOAD;
      out_error_message = u"Update checksum verification failed.";
      return false;
    }
  }

  if (!::MoveFileExW(part_path.value().c_str(),
                     out_installer_path.value().c_str(),
                     MOVEFILE_REPLACE_EXISTING)) {
    ::DeleteFileW(part_path.value().c_str());
    out_error_status = VersionUpdater::FAILED_DOWNLOAD;
    out_error_message = u"Failed finalizing temporary installer.";
    return false;
  }

  return true;
}

bool DownloadAndVerifyInstaller(
    const std::wstring& download_url,
    const std::string& version_str,
    int64_t expected_size,
    const std::string& expected_sha256,
    const std::shared_ptr<std::atomic<bool>>& cancelled,
    const ProgressReporter& progress_cb,
    base::FilePath& out_installer_path,
    VersionUpdater::Status& out_error_status,
    std::u16string& out_error_message) {
  constexpr int kMaxDownloadAttempts = 3;
  for (int attempt = 0; attempt < kMaxDownloadAttempts; ++attempt) {
    if (DownloadAndVerifyInstallerAttempt(
            download_url, version_str, expected_size, expected_sha256,
            cancelled, progress_cb, out_installer_path, out_error_status,
            out_error_message)) {
      return true;
    }
    if (cancelled->load(std::memory_order_relaxed) ||
        out_error_status == VersionUpdater::FAILED_HTTP) {
      return false;
    }
    if (attempt + 1 < kMaxDownloadAttempts) {
      base::PlatformThread::Sleep(base::Milliseconds(600 * (attempt + 1)));
    }
  }
  return false;
}

bool ExecuteStagedInstaller(const base::FilePath& installer_path,
                            bool is_per_user,
                            DWORD& out_exit_code,
                            std::u16string& out_error_message) {
  out_exit_code = 1;
  if (is_per_user) {
    const std::wstring cmd_line =
        L"\"" + installer_path.value() + L"\" --silent --do-not-launch-chrome";
    PROCESS_INFORMATION pi = {};
    bool launched = false;
    for (int attempt = 0; attempt < 8; ++attempt) {
      std::vector<wchar_t> cmd_buf(cmd_line.begin(), cmd_line.end());
      cmd_buf.push_back(L'\0');
      STARTUPINFOW si = {};
      si.cb = sizeof(si);
      if (::CreateProcessW(nullptr, cmd_buf.data(), nullptr, nullptr, FALSE,
                           CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        launched = true;
        break;
      }
      base::PlatformThread::Sleep(base::Milliseconds(150));
    }
    if (!launched) {
      out_error_message = u"Failed to launch update installer.";
      return false;
    }
    ::CloseHandle(pi.hThread);
    ::WaitForSingleObject(pi.hProcess, 240000);
    ::GetExitCodeProcess(pi.hProcess, &out_exit_code);
    ::CloseHandle(pi.hProcess);
    return true;
  }

  // System-level installation (`Program Files`): elevate via ShellExecuteExW.
  const std::wstring params = L"--silent --do-not-launch-chrome --system-level";
  SHELLEXECUTEINFOW sei = {};
  sei.cbSize = sizeof(sei);
  sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
  sei.lpVerb = L"runas";
  sei.lpFile = installer_path.value().c_str();
  sei.lpParameters = params.c_str();
  sei.nShow = SW_HIDE;
  if (!::ShellExecuteExW(&sei) || !sei.hProcess) {
    const DWORD err = ::GetLastError();
    out_error_message = (err == ERROR_CANCELLED)
                            ? u"Administrator permission was cancelled."
                            : u"Failed to launch elevated update installer.";
    return false;
  }
  ::WaitForSingleObject(sei.hProcess, 240000);
  ::GetExitCodeProcess(sei.hProcess, &out_exit_code);
  ::CloseHandle(sei.hProcess);
  return true;
}

UpdateCheckResult RunSeleniumUpdate(
    std::shared_ptr<std::atomic<bool>> cancelled,
    ProgressReporter progress_cb) {
  // Synchronize with any background silent update worker so we never run two
  // concurrent downloads or `setup.exe` extractions simultaneously.
  ScopedUpdaterMutex mutex_lock(60000);

  if (std::optional<base::Version> pending = DetectStagedPendingVersion()) {
    return {VersionUpdater::NEARLY_UPDATED, 100, pending->GetString(), 0,
            std::u16string()};
  }

  ScopedWinHttp session, connect, request;
  DWORD http_status = 0;
  DWORD winhttp_err = 0;
  if (!OpenWinHttpRequest(kManifestUrl, /*bypass_cache=*/true, session, connect,
                          request, http_status, winhttp_err)) {
    return {IsOfflineWinHttpError(winhttp_err) ? VersionUpdater::FAILED_OFFLINE
                                               : VersionUpdater::FAILED,
            0, std::string(), 0, u"Unable to reach update server."};
  }
  if (http_status >= 400) {
    return {VersionUpdater::FAILED_HTTP, 0, std::string(), 0,
            u"Update server returned HTTP " +
                base::NumberToString16(http_status) + u"."};
  }

  std::string response_data;
  DWORD bytes_read = 0;
  std::vector<char> buffer(4096);
  while (::WinHttpReadData(request.h, buffer.data(),
                           static_cast<DWORD>(buffer.size()), &bytes_read) &&
         bytes_read > 0) {
    response_data.append(buffer.data(), bytes_read);
    if (response_data.size() > 512 * 1024) {
      return {VersionUpdater::FAILED, 0, std::string(), 0,
              u"Update manifest exceeds size limit."};
    }
  }

  std::optional<base::Value> val = base::JSONReader::Read(response_data, 0);
  if (!val || !val->is_dict()) {
    return {VersionUpdater::FAILED, 0, std::string(), 0,
            u"Invalid update manifest."};
  }

  const base::DictValue& root_dict = val->GetDict();
  const base::DictValue* release_dict = root_dict.FindDict("latest");
  if (!release_dict) {
    release_dict = &root_dict;
  }

  const std::string* ver_str = release_dict->FindString("version");
  if (!ver_str) {
    ver_str = root_dict.FindString("version");
  }
  if (!ver_str) {
    return {VersionUpdater::FAILED, 0, std::string(), 0,
            u"Missing version in update manifest."};
  }

  base::Version remote_ver(*ver_str);
  const base::Version& current_ver = version_info::GetVersion();
  if (!remote_ver.IsValid() || !current_ver.IsValid() ||
      remote_ver <= current_ver) {
    return {VersionUpdater::UPDATED, 0, std::string(), 0, std::u16string()};
  }

  if (std::optional<base::Version> pending = DetectStagedPendingVersion()) {
    if (*pending >= remote_ver) {
      return {VersionUpdater::NEARLY_UPDATED, 100, pending->GetString(), 0,
              std::u16string()};
    }
  }

  const bool is_per_user = InstallUtil::IsPerUserInstall();
  const std::string* url_str = release_dict->FindString("download_url");
  if (!url_str) {
    url_str = root_dict.FindString("download_url");
  }
  if (!url_str || url_str->empty()) {
    return {VersionUpdater::FAILED, 0, std::string(), 0,
            u"Missing download URL in update manifest."};
  }

  const std::string* sha_str = release_dict->FindString("sha256");
  if (!sha_str) {
    sha_str = root_dict.FindString("sha256");
  }
  const std::string expected_sha = sha_str ? *sha_str : std::string();

  std::optional<double> size_opt = release_dict->FindDouble("size_bytes");
  if (!size_opt) {
    size_opt = root_dict.FindDouble("size_bytes");
  }
  const int64_t expected_size =
      size_opt ? static_cast<int64_t>(*size_opt) : 0;

  progress_cb.Run(0, *ver_str, expected_size);

  base::FilePath installer_path;
  VersionUpdater::Status dl_err_status = VersionUpdater::FAILED_DOWNLOAD;
  std::u16string dl_err_msg;
  if (!DownloadAndVerifyInstaller(base::UTF8ToWide(*url_str), *ver_str,
                                  expected_size, expected_sha, cancelled,
                                  progress_cb, installer_path, dl_err_status,
                                  dl_err_msg)) {
    return {dl_err_status, 0, *ver_str, expected_size, dl_err_msg};
  }

  if (cancelled->load(std::memory_order_relaxed)) {
    ::DeleteFileW(installer_path.value().c_str());
    return {VersionUpdater::FAILED, 0, std::string(), 0, std::u16string()};
  }

  progress_cb.Run(95, *ver_str, expected_size);

  DWORD exit_code = 1;
  std::u16string exec_err_msg;
  const bool launched = ExecuteStagedInstaller(installer_path, is_per_user,
                                               exit_code, exec_err_msg);
  ::DeleteFileW(installer_path.value().c_str());

  if (!launched) {
    return {VersionUpdater::FAILED, 0, *ver_str, expected_size, exec_err_msg};
  }

  const base::Version post_install_ver =
      InstallUtil::GetChromeVersion(!is_per_user);
  if (exit_code == 0 || upgrade_util::IsUpdatePendingRestart() ||
      (post_install_ver.IsValid() && post_install_ver >= remote_ver)) {
    return {VersionUpdater::NEARLY_UPDATED, 100, *ver_str, expected_size,
            std::u16string()};
  }

  return {VersionUpdater::FAILED, 0, *ver_str, expected_size,
          u"Installer failed with exit code " +
              base::NumberToString16(exit_code) + u"."};
}

class VersionUpdaterWin;

class SeleniumUpdateCoordinator {
 public:
  static SeleniumUpdateCoordinator& Get() {
    static base::NoDestructor<SeleniumUpdateCoordinator> instance;
    return *instance;
  }

  void SubscribeAndStart(base::WeakPtr<VersionUpdaterWin> listener);
  void Unsubscribe(const VersionUpdaterWin* listener);

 private:
  friend class base::NoDestructor<SeleniumUpdateCoordinator>;
  SeleniumUpdateCoordinator()
      : cancelled_(std::make_shared<std::atomic<bool>>(false)) {}

  void PruneExpiredListeners();
  void Broadcast(VersionUpdater::Status status,
                 int progress,
                 const std::string& version,
                 int64_t size,
                 const std::u16string& message);
  void OnProgress(int progress, const std::string& version, int64_t size);
  void OnFinished(UpdateCheckResult result);

  bool in_flight_ = false;
  int last_progress_ = 0;
  std::string active_version_;
  int64_t active_size_ = 0;
  std::shared_ptr<std::atomic<bool>> cancelled_;
  std::vector<base::WeakPtr<VersionUpdaterWin>> listeners_;
  base::WeakPtrFactory<SeleniumUpdateCoordinator> weak_factory_{this};
};

class VersionUpdaterWin : public VersionUpdater {
 public:
  VersionUpdaterWin() = default;
  VersionUpdaterWin(const VersionUpdaterWin&) = delete;
  VersionUpdaterWin& operator=(const VersionUpdaterWin&) = delete;

  ~VersionUpdaterWin() override {
    SeleniumUpdateCoordinator::Get().Unsubscribe(this);
  }

  void CheckForUpdate(StatusCallback callback, PromoteCallback) override {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    callback_ = std::move(callback);
    SeleniumUpdateCoordinator::Get().SubscribeAndStart(
        weak_factory_.GetWeakPtr());
  }

  void NotifyStatus(Status status,
                    int progress,
                    const std::string& version,
                    int64_t update_size,
                    const std::u16string& message) {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    if (callback_) {
      callback_.Run(status, progress, false, false, version, update_size,
                    message);
    }
  }

 private:
  StatusCallback callback_;
  base::WeakPtrFactory<VersionUpdaterWin> weak_factory_{this};
};

void SeleniumUpdateCoordinator::PruneExpiredListeners() {
  std::erase_if(listeners_, [](const base::WeakPtr<VersionUpdaterWin>& ptr) {
    return !ptr;
  });
}

void SeleniumUpdateCoordinator::SubscribeAndStart(
    base::WeakPtr<VersionUpdaterWin> listener) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (!listener) {
    return;
  }
  PruneExpiredListeners();
  const bool already_registered = std::ranges::any_of(
      listeners_, [&](const base::WeakPtr<VersionUpdaterWin>& existing) {
        return existing.get() == listener.get();
      });
  if (!already_registered) {
    listeners_.push_back(listener);
  }

  if (in_flight_) {
    // Attach late-opening `chrome://settings/help` tab to the active job.
    listener->NotifyStatus(
        active_version_.empty() ? VersionUpdater::CHECKING
                                : VersionUpdater::UPDATING,
        last_progress_, active_version_, active_size_, std::u16string());
    return;
  }

  in_flight_ = true;
  last_progress_ = 0;
  active_version_.clear();
  active_size_ = 0;
  cancelled_->store(false, std::memory_order_relaxed);

  Broadcast(VersionUpdater::CHECKING, 0, std::string(), 0, std::u16string());

  scoped_refptr<base::SequencedTaskRunner> ui_runner =
      base::SingleThreadTaskRunner::GetCurrentDefault();
  ProgressReporter progress_cb = base::BindRepeating(
      [](scoped_refptr<base::SequencedTaskRunner> runner,
         base::WeakPtr<SeleniumUpdateCoordinator> weak_self, int progress,
         const std::string& version, int64_t update_size) {
        runner->PostTask(
            FROM_HERE,
            base::BindOnce(&SeleniumUpdateCoordinator::OnProgress, weak_self,
                           progress, version, update_size));
      },
      ui_runner, weak_factory_.GetWeakPtr());

  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&RunSeleniumUpdate, cancelled_, progress_cb),
      base::BindOnce(&SeleniumUpdateCoordinator::OnFinished,
                     weak_factory_.GetWeakPtr()));
}

void SeleniumUpdateCoordinator::Unsubscribe(const VersionUpdaterWin* listener) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  std::erase_if(listeners_, [&](const base::WeakPtr<VersionUpdaterWin>& ptr) {
    return !ptr || ptr.get() == listener;
  });
  // Allow an in-flight download/install to finish staging in the background so
  // closing `chrome://settings/help` mid-download still completes the update
  // and lights up the toolbar Relaunch chip!
}

void SeleniumUpdateCoordinator::Broadcast(VersionUpdater::Status status,
                                          int progress,
                                          const std::string& version,
                                          int64_t size,
                                          const std::u16string& message) {
  PruneExpiredListeners();
  const auto snapshot = listeners_;
  for (const auto& listener : snapshot) {
    if (listener) {
      listener->NotifyStatus(status, progress, version, size, message);
    }
  }
}

void SeleniumUpdateCoordinator::OnProgress(int progress,
                                           const std::string& version,
                                           int64_t size) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  last_progress_ = progress;
  active_version_ = version;
  active_size_ = size;
  Broadcast(VersionUpdater::UPDATING, progress, version, size,
            std::u16string());
}

void SeleniumUpdateCoordinator::OnFinished(UpdateCheckResult result) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  in_flight_ = false;
  last_progress_ = result.progress;

  if (result.status == VersionUpdater::NEARLY_UPDATED && g_browser_process) {
    base::Version staged_ver(result.version);
    if (!staged_ver.IsValid()) {
      if (std::optional<base::Version> detected = DetectStagedPendingVersion()) {
        staged_ver = *detected;
      }
    }
    if (staged_ver.IsValid() && staged_ver > version_info::GetVersion()) {
      g_browser_process->GetBuildState()->SetUpdate(
          BuildState::UpdateType::kNormalUpdate, staged_ver, std::nullopt);
    }
  }

  Broadcast(result.status, result.progress, result.version, result.update_size,
            result.message);
}

}  // namespace

std::unique_ptr<VersionUpdater> VersionUpdater::Create(
    content::WebContents* web_contents) {
  return std::make_unique<VersionUpdaterWin>();
}
