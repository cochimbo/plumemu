#include "frontend/http.h"

#include "core/app_info.h"

#include <cstdio>
#include <string>

#ifndef _WIN32
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <wininet.h>
#endif

namespace plum {

// No answer is worth more than this in memory: a server (or whoever sits in between) that
// keeps sending is cut off, and the call fails with status 0.
constexpr size_t kMaxBody = 256u * 1024 * 1024;

#ifdef _WIN32

namespace {

HINTERNET openInternet(const std::string& userAgent) {
    const std::wstring agent(userAgent.begin(), userAgent.end());
    HINTERNET net = InternetOpenW(agent.c_str(), INTERNET_OPEN_TYPE_PRECONFIG, nullptr, nullptr, 0);
    if (!net) return nullptr;
    DWORD timeout = 15000;
    InternetSetOptionW(net, INTERNET_OPTION_CONNECT_TIMEOUT, &timeout, sizeof timeout);
    InternetSetOptionW(net, INTERNET_OPTION_RECEIVE_TIMEOUT, &timeout, sizeof timeout);
    return net;
}

// The status of the answer to `request`, and its body: only a 200's with `onlyOk`.
int readAnswer(HINTERNET request, std::vector<uint8_t>& body, bool onlyOk) {
    DWORD code = 0, size = sizeof code;
    int status = 0;
    if (HttpQueryInfoW(request, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &code, &size, nullptr))
        status = static_cast<int>(code);
    char buffer[16384];
    DWORD read = 0;
    while ((status == 200 || (!onlyOk && status > 0)) && InternetReadFile(request, buffer, sizeof buffer, &read) &&
           read > 0)
    {
        body.insert(body.end(), buffer, buffer + read);
        if (body.size() > kMaxBody) {
            body.clear();
            return 0;
        }
    }
    return status;
}

int get(const std::string& url, const std::string& userAgent, std::vector<uint8_t>& body, bool onlyOk) {
    body.clear();
    HINTERNET net = openInternet(userAgent);
    if (!net) return 0;
    const std::wstring wide(url.begin(), url.end());  // percent-encoded, so plain ASCII
    HINTERNET request = InternetOpenUrlW(net, wide.c_str(), nullptr, 0,
                                         INTERNET_FLAG_NO_UI | INTERNET_FLAG_NO_COOKIES | INTERNET_FLAG_RELOAD, 0);
    int status = 0;
    if (request) {
        status = readAnswer(request, body, onlyOk);
        InternetCloseHandle(request);
    }
    InternetCloseHandle(net);
    return status;
}

int post(const std::string& url, const std::string& data, const std::string& userAgent, std::vector<uint8_t>& body) {
    body.clear();
    const std::wstring wide(url.begin(), url.end());
    wchar_t host[256] = {}, path[2048] = {};
    URL_COMPONENTSW parts{};
    parts.dwStructSize = sizeof parts;
    parts.lpszHostName = host;
    parts.dwHostNameLength = 256;
    parts.lpszUrlPath = path;
    parts.dwUrlPathLength = 2048;
    if (!InternetCrackUrlW(wide.c_str(), 0, 0, &parts)) return 0;
    HINTERNET net = openInternet(userAgent);
    if (!net) return 0;
    int status = 0;
    if (HINTERNET connection = InternetConnectW(net, host, parts.nPort, nullptr, nullptr, INTERNET_SERVICE_HTTP, 0, 0)) {
        DWORD flags = INTERNET_FLAG_NO_UI | INTERNET_FLAG_NO_COOKIES | INTERNET_FLAG_RELOAD;
        if (parts.nScheme == INTERNET_SCHEME_HTTPS) flags |= INTERNET_FLAG_SECURE;
        if (HINTERNET request = HttpOpenRequestW(connection, L"POST", path, nullptr, nullptr, nullptr, flags, 0)) {
            static const wchar_t kType[] = L"Content-Type: application/x-www-form-urlencoded\r\n";
            if (HttpSendRequestW(request, kType, static_cast<DWORD>(-1), const_cast<char*>(data.data()),
                                 static_cast<DWORD>(data.size())))
                status = readAnswer(request, body, false);
            InternetCloseHandle(request);
        }
        InternetCloseHandle(connection);
    }
    InternetCloseHandle(net);
    return status;
}

}  // namespace

int httpGet(const std::string& url, std::vector<uint8_t>& body) { return get(url, appInfo().name, body, true); }

int httpRequest(const std::string& url, const std::string& data, const std::string& userAgent,
                std::vector<uint8_t>& body) {
    return data.empty() ? get(url, userAgent, body, false) : post(url, data, userAgent, body);
}

#else

namespace {

// Runs curl without a shell: the arguments are an array, and the URL and the form data
// (which carry the account's password) go in through its standard input as a config
// file, so they are not in the command line that `ps` shows to every user.
int curl(const std::string& url, const std::string& data, const std::string& userAgent, std::vector<uint8_t>& body,
         bool onlyOk) {
    body.clear();
    // Percent-encoded text has none of these; anything else would end the config's string.
    for (const std::string* s : {&url, &data, &userAgent})
        if (s->find_first_of("\"\\\r\n") != std::string::npos) return 0;
    std::string config = "url = \"" + url + "\"\nuser-agent = \"" + userAgent + "\"\n";
    if (!data.empty()) config += "data-binary = \"" + data + "\"\n";

    int toChild[2], fromChild[2];
    if (pipe(toChild) != 0) return 0;
    if (pipe(fromChild) != 0) {
        close(toChild[0]);
        close(toChild[1]);
        return 0;
    }
    const pid_t pid = fork();
    if (pid < 0) {
        for (int fd : {toChild[0], toChild[1], fromChild[0], fromChild[1]}) close(fd);
        return 0;
    }
    if (pid == 0) {
        dup2(toChild[0], 0);
        dup2(fromChild[1], 1);
        const int devNull = open("/dev/null", O_WRONLY);
        if (devNull >= 0) dup2(devNull, 2);
        for (int fd : {toChild[0], toChild[1], fromChild[0], fromChild[1]}) close(fd);
        // Only http(s), and a redirect only to https; no more than kMaxBody bytes.
        const std::string maxSize = std::to_string(kMaxBody);
        const char* argv[] = {"curl", "-sSL", "--max-time", "60", "--proto", "=http,https", "--proto-redir", "=https",
                              "--max-redirs", "5", "--max-filesize", maxSize.c_str(), "-w", "\n%{http_code}",
                              "-K", "-", nullptr};
        execvp("curl", const_cast<char* const*>(argv));
        _exit(127);
    }
    close(toChild[0]);
    close(fromChild[1]);
    // The config is small (a pipe holds 64 KiB): written whole before reading the answer.
    const char* p = config.data();
    size_t left = config.size();
    while (left > 0) {
        const ssize_t n = write(toChild[1], p, left);
        if (n <= 0) break;
        p += n;
        left -= static_cast<size_t>(n);
    }
    close(toChild[1]);
    char buffer[16384];
    ssize_t n;
    bool tooBig = false;
    while ((n = read(fromChild[0], buffer, sizeof buffer)) > 0) {
        if (body.size() + static_cast<size_t>(n) > kMaxBody + 16) {
            tooBig = true;
            break;
        }
        body.insert(body.end(), buffer, buffer + n);
    }
    close(fromChild[0]);
    if (tooBig) kill(pid, SIGKILL);
    int wait = 0;
    waitpid(pid, &wait, 0);
    if (tooBig) {
        body.clear();
        return 0;
    }
    // The status code is on the last line, after the body.
    size_t line = body.size();
    while (line > 0 && body[line - 1] != '\n') --line;
    int status = 0;
    for (size_t i = line; i < body.size(); ++i)
        if (body[i] >= '0' && body[i] <= '9') status = status * 10 + (body[i] - '0');
    body.resize(line > 0 ? line - 1 : 0);
    if (status != 200 && onlyOk) body.clear();
    return status;
}

}  // namespace

int httpGet(const std::string& url, std::vector<uint8_t>& body) { return curl(url, {}, appInfo().name, body, true); }

int httpRequest(const std::string& url, const std::string& data, const std::string& userAgent,
                std::vector<uint8_t>& body) {
    return curl(url, data, userAgent, body, false);
}

#endif

}  // namespace plum
