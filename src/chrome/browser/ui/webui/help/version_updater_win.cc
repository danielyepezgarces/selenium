// Copyright 2026 The Chromium Authors and Daniel Yepez Garces
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/help/version_updater.h"

#include <windows.h>
#include <bcrypt.h>
#include <winhttp.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "winhttp.lib")

#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/values.h"
#include "base/version.h"
#include "chrome/browser/first_run/upgrade_util.h"
#include "components/version_info/version_info.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/web_contents.h"

namespace {

constexpr wchar_t kUserAgent[] = L"Selenium-Browser/1.0";
constexpr wchar_t kManifestUrl[] =
    L"https://update.dyepezg.dev/dl/selenium/version.json";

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
      WinHttpCloseHandle(h);
    }
  }
  ScopedWinHttp(const ScopedWinHttp&) = delete;
  ScopedWinHttp& operator=(const ScopedWinHttp&) = delete;
  HINTERNET h;
};

struct ScopedWinHandle {
  explicit ScopedWinHandle(HANDLE handle = INVALID_HANDLE_VALUE) : h(handle) {}
  ~ScopedWinHandle() {
    if (h != INVALID_HANDLE_VALUE && h != nullptr) {
      ::CloseHandle(h);
    }
  }
  ScopedWinHandle(const ScopedWinHandle&) = delete;
  ScopedWinHandle& operator=(const ScopedWinHandle&) = delete;
  HANDLE h;
};

struct ScopedBCryptAlg {
  BCRYPT_ALG_HANDLE h = nullptr;
  ~ScopedBCryptAlg() {
    if (h) {
      BCryptCloseAlgorithmProvider(h, 0);
    }
  }
};

struct ScopedBCryptHash {
  BCRYPT_HASH_HANDLE h = nullptr;
  ~ScopedBCryptHash() {
    if (h) {
      BCryptDestroyHash(h);
    }
  }
};

bool OpenWinHttpRequest(const std::wstring& url,
                        ScopedWinHttp& session,
                        ScopedWinHttp& connect,
                        ScopedWinHttp& request,
                        DWORD& out_status_code,
                        DWORD& out_winhttp_error) {
  out_status_code = 0;
  out_winhttp_error = 0;

  URL_COMPONENTS components = {};
  components.dwStructSize = sizeof(components);
  wchar_t host[256] = {};
  wchar_t path[2048] = {};
  components.lpszHostName = host;
  components.dwHostNameLength = std::size(host);
  components.lpszUrlPath = path;
  components.dwUrlPathLength = std::size(path);

  if (!WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.size()), 0,
                       &components)) {
    out_winhttp_error = GetLastError();
    return false;
  }

  session.h = WinHttpOpen(kUserAgent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                          WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!session.h) {
    session.h = WinHttpOpen(kUserAgent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  }
  if (!session.h) {
    out_winhttp_error = GetLastError();
    return false;
  }

  WinHttpSetTimeouts(session.h, 8000, 10000, 15000, 30000);

  connect.h = WinHttpConnect(session.h, host, components.nPort, 0);
  if (!connect.h) {
    out_winhttp_error = GetLastError();
    return false;
  }

  DWORD flags =
      (components.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
  request.h = WinHttpOpenRequest(connect.h, L"GET", path, nullptr,
                                 WINHTTP_NO_REFERER,
                                 WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
  if (!request.h) {
    out_winhttp_error = GetLastError();
    return false;
  }

  DWORD redirect_policy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
  WinHttpSetOption(request.h, WINHTTP_OPTION_REDIRECT_POLICY, &redirect_policy,
                   sizeof(redirect_policy));

  if (!WinHttpSendRequest(request.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                          WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
      !WinHttpReceiveResponse(request.h, nullptr)) {
    out_winhttp_error = GetLastError();
    return false;
  }

  DWORD size = sizeof(out_status_code);
  WinHttpQueryHeaders(
      request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
      WINHTTP_HEADER_NAME_BY_INDEX, &out_status_code, &size,
      WINHTTP_NO_HEADER_INDEX);
  return true;
}

bool DownloadAndVerifyInstaller(const std::wstring& download_url,
                                const std::string& version_str,
                                int64_t expected_size,
                                const std::string& expected_sha256,
                                const std::shared_ptr<std::atomic<bool>>& cancelled,
                                const ProgressReporter& progress_cb,
                                std::wstring& out_installer_path,
                                VersionUpdater::Status& out_error_status,
                                std::u16string& out_error_message) {
  ScopedWinHttp session, connect, request;
  DWORD http_status = 0;
  DWORD winhttp_err = 0;
  if (!OpenWinHttpRequest(download_url, session, connect, request, http_status,
                          winhttp_err)) {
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

  DWORD64 content_length = 0;
  DWORD len_size = sizeof(content_length);
  if (WinHttpQueryHeaders(
          request.h,
          WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER64,
          WINHTTP_HEADER_NAME_BY_INDEX, &content_length, &len_size,
          WINHTTP_NO_HEADER_INDEX) &&
      content_length > 0) {
    expected_size = static_cast<int64_t>(content_length);
  }

  wchar_t temp_path[MAX_PATH] = {};
  DWORD temp_len = GetTempPathW(MAX_PATH, temp_path);
  if (temp_len == 0 || temp_len >= MAX_PATH) {
    out_error_status = VersionUpdater::FAILED_DOWNLOAD;
    out_error_message = u"Failed to resolve temp directory.";
    return false;
  }

  std::wstring update_dir = std::wstring(temp_path) + L"SeleniumUpdate";
  CreateDirectoryW(update_dir.c_str(), nullptr);

  out_installer_path = update_dir + L"\\selenium_" +
                       base::UTF8ToWide(version_str) + L"_installer.exe";
  ScopedWinHandle file(CreateFileW(
      out_installer_path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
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
    if (BCryptOpenAlgorithmProvider(&alg.h, BCRYPT_SHA256_ALGORITHM, nullptr,
                                    0) != 0 ||
        BCryptGetProperty(alg.h, BCRYPT_OBJECT_LENGTH,
                          reinterpret_cast<PUCHAR>(&hash_obj_len),
                          sizeof(hash_obj_len), &data_len, 0) != 0) {
      out_error_status = VersionUpdater::FAILED_DOWNLOAD;
      out_error_message = u"Failed to initialize SHA-256 verification.";
      return false;
    }
    hash_obj.resize(hash_obj_len);
    if (BCryptCreateHash(alg.h, &hash.h, hash_obj.data(), hash_obj_len, nullptr,
                         0, 0) != 0) {
      out_error_status = VersionUpdater::FAILED_DOWNLOAD;
      out_error_message = u"Failed to create SHA-256 hash.";
      return false;
    }
  }

  std::vector<uint8_t> buffer(64 * 1024);
  int64_t total_downloaded = 0;
  int last_reported_pct = -1;

  for (;;) {
    if (cancelled->load(std::memory_order_relaxed)) {
      DeleteFileW(out_installer_path.c_str());
      out_error_status = VersionUpdater::FAILED_DOWNLOAD;
      return false;
    }

    DWORD bytes_read = 0;
    if (!WinHttpReadData(request.h, buffer.data(),
                         static_cast<DWORD>(buffer.size()), &bytes_read)) {
      winhttp_err = GetLastError();
      DeleteFileW(out_installer_path.c_str());
      out_error_status = IsOfflineWinHttpError(winhttp_err)
                             ? VersionUpdater::FAILED_OFFLINE
                             : VersionUpdater::FAILED_DOWNLOAD;
      out_error_message = u"Interrupted while downloading update.";
      return false;
    }
    if (bytes_read == 0) {
      break;
    }

    DWORD bytes_written = 0;
    if (!WriteFile(file.h, buffer.data(), bytes_read, &bytes_written,
                   nullptr) ||
        bytes_written != bytes_read) {
      DeleteFileW(out_installer_path.c_str());
      out_error_status = VersionUpdater::FAILED_DOWNLOAD;
      out_error_message = u"Failed writing update to disk.";
      return false;
    }

    if (hash.h) {
      BCryptHashData(hash.h, buffer.data(), bytes_read, 0);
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

  // Close file handle before running the installer.
  ::CloseHandle(file.h);
  file.h = INVALID_HANDLE_VALUE;

  if (hash.h) {
    uint8_t digest[32] = {};
    if (BCryptFinishHash(hash.h, digest, sizeof(digest), 0) != 0) {
      DeleteFileW(out_installer_path.c_str());
      out_error_status = VersionUpdater::FAILED_DOWNLOAD;
      out_error_message = u"Failed computing SHA-256 checksum.";
      return false;
    }
    std::string actual_sha = base::ToLowerASCII(base::HexEncode(digest));
    if (actual_sha != base::ToLowerASCII(expected_sha256)) {
      DeleteFileW(out_installer_path.c_str());
      out_error_status = VersionUpdater::FAILED_DOWNLOAD;
      out_error_message = u"Update checksum verification failed.";
      return false;
    }
  }

  return true;
}

UpdateCheckResult RunSeleniumUpdate(
    std::shared_ptr<std::atomic<bool>> cancelled,
    ProgressReporter progress_cb) {
  if (upgrade_util::IsUpdatePendingRestart()) {
    return {VersionUpdater::NEARLY_UPDATED, 100, std::string(), 0,
            std::u16string()};
  }

  ScopedWinHttp session, connect, request;
  DWORD http_status = 0;
  DWORD winhttp_err = 0;
  if (!OpenWinHttpRequest(kManifestUrl, session, connect, request, http_status,
                          winhttp_err)) {
    return {IsOfflineWinHttpError(winhttp_err) ? VersionUpdater::FAILED_OFFLINE
                                               : VersionUpdater::FAILED,
            0, std::string(), 0,
            u"Unable to reach update server."};
  }
  if (http_status >= 400) {
    return {VersionUpdater::FAILED_HTTP, 0, std::string(), 0,
            u"Update server returned HTTP " +
                base::NumberToString16(http_status) + u"."};
  }

  std::string response_data;
  DWORD bytes_read = 0;
  char buffer[4096];
  while (WinHttpReadData(request.h, buffer, sizeof(buffer), &bytes_read) &&
         bytes_read > 0) {
    response_data.append(buffer, bytes_read);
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

  if (upgrade_util::IsUpdatePendingRestart()) {
    return {VersionUpdater::NEARLY_UPDATED, 100, *ver_str, 0,
            std::u16string()};
  }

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
  std::string expected_sha = sha_str ? *sha_str : std::string();

  std::optional<double> size_opt = release_dict->FindDouble("size_bytes");
  if (!size_opt) {
    size_opt = root_dict.FindDouble("size_bytes");
  }
  int64_t expected_size = size_opt ? static_cast<int64_t>(*size_opt) : 0;

  progress_cb.Run(0, *ver_str, expected_size);

  std::wstring installer_path;
  VersionUpdater::Status dl_err_status = VersionUpdater::FAILED_DOWNLOAD;
  std::u16string dl_err_msg;
  if (!DownloadAndVerifyInstaller(base::UTF8ToWide(*url_str), *ver_str,
                                  expected_size, expected_sha, cancelled,
                                  progress_cb, installer_path, dl_err_status,
                                  dl_err_msg)) {
    return {dl_err_status, 0, *ver_str, expected_size, dl_err_msg};
  }

  if (cancelled->load(std::memory_order_relaxed)) {
    DeleteFileW(installer_path.c_str());
    return {VersionUpdater::FAILED, 0, std::string(), 0, std::u16string()};
  }

  progress_cb.Run(95, *ver_str, expected_size);

  std::wstring cmd_line =
      L"\"" + installer_path + L"\" --silent --do-not-launch-chrome";
  std::vector<wchar_t> cmd_buf(cmd_line.begin(), cmd_line.end());
  cmd_buf.push_back(L'\0');

  STARTUPINFOW si = {sizeof(si)};
  PROCESS_INFORMATION pi = {};
  if (!::CreateProcessW(nullptr, cmd_buf.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
    DeleteFileW(installer_path.c_str());
    return {VersionUpdater::FAILED, 0, *ver_str, expected_size,
            u"Failed to launch update installer."};
  }

  ::CloseHandle(pi.hThread);
  ::WaitForSingleObject(pi.hProcess, 180000);
  DWORD exit_code = 1;
  ::GetExitCodeProcess(pi.hProcess, &exit_code);
  ::CloseHandle(pi.hProcess);

  DeleteFileW(installer_path.c_str());

  if (exit_code == 0 || upgrade_util::IsUpdatePendingRestart()) {
    return {VersionUpdater::NEARLY_UPDATED, 100, *ver_str, expected_size,
            std::u16string()};
  }

  return {VersionUpdater::FAILED, 0, *ver_str, expected_size,
          u"Installer failed with exit code " +
              base::NumberToString16(exit_code) + u"."};
}

class VersionUpdaterWin : public VersionUpdater {
 public:
  VersionUpdaterWin()
      : cancelled_(std::make_shared<std::atomic<bool>>(false)),
        weak_factory_(this) {}

  VersionUpdaterWin(const VersionUpdaterWin&) = delete;
  VersionUpdaterWin& operator=(const VersionUpdaterWin&) = delete;

  ~VersionUpdaterWin() override {
    cancelled_->store(true, std::memory_order_relaxed);
  }

  void CheckForUpdate(StatusCallback callback, PromoteCallback) override {
    callback_ = std::move(callback);
    if (is_updating_) {
      return;
    }
    is_updating_ = true;
    cancelled_->store(false, std::memory_order_relaxed);

    callback_.Run(CHECKING, 0, false, false, std::string(), 0,
                  std::u16string());

    scoped_refptr<base::SequencedTaskRunner> ui_runner =
        base::SingleThreadTaskRunner::GetCurrentDefault();
    ProgressReporter progress_cb = base::BindRepeating(
        [](scoped_refptr<base::SequencedTaskRunner> runner,
           base::WeakPtr<VersionUpdaterWin> weak_this, int progress,
           const std::string& version, int64_t update_size) {
          runner->PostTask(
              FROM_HERE,
              base::BindOnce(&VersionUpdaterWin::OnUpdateProgress, weak_this,
                             progress, version, update_size));
        },
        ui_runner, weak_factory_.GetWeakPtr());

    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
        base::BindOnce(&RunSeleniumUpdate, cancelled_, progress_cb),
        base::BindOnce(&VersionUpdaterWin::OnUpdateFinished,
                       weak_factory_.GetWeakPtr()));
  }

 private:
  void OnUpdateProgress(int progress,
                        const std::string& version,
                        int64_t update_size) {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    if (callback_) {
      callback_.Run(UPDATING, progress, false, false, version, update_size,
                    std::u16string());
    }
  }

  void OnUpdateFinished(UpdateCheckResult result) {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    is_updating_ = false;
    if (callback_) {
      callback_.Run(result.status, result.progress, false, false,
                    result.version, result.update_size, result.message);
    }
  }

  bool is_updating_ = false;
  std::shared_ptr<std::atomic<bool>> cancelled_;
  StatusCallback callback_;
  base::WeakPtrFactory<VersionUpdaterWin> weak_factory_;
};

}  // namespace

std::unique_ptr<VersionUpdater> VersionUpdater::Create(
    content::WebContents* web_contents) {
  return std::make_unique<VersionUpdaterWin>();
}
