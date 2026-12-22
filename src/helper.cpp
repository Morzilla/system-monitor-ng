/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// ng-system-monitor-helper: what the monitor may do to the pieces of the system, once the administrator's password
// has been given. pkexec starts it as root, and it talks with the window that started it over its standard input and
// output only; it ends with the window. The window itself never runs as root. No Qt in here, and no files written:
// the less there is, the less can go wrong.
//
//   signal ID PID START term|kill
//   slow   ID PID START          a low priority; undone by "usual", and at the end of the helper, with what it has
//                                started meanwhile
//   usual  ID PID START
//   cpus   ID PID START 0,1,2
// Each is answered with "ID done|gone|protected|refused". START is the process's start time, from /proc/PID/stat:
// PIDs are reused.

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <csignal>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

#include <fcntl.h>
#include <sched.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace
{
using Pid = pid_t;
constexpr int SlowNice = 10;
constexpr int MostCpus = 8192;
constexpr std::size_t LongestLine = 65536;
constexpr unsigned long KernelThread = 0x00200000; // PF_KTHREAD

struct Stat {
    Pid parent = 0;
    Pid group = 0;
    unsigned long flags = 0;
    unsigned long long start = 0;
};

std::optional<Stat> readStat(const std::string &path)
{
    std::ifstream file(path);
    const std::string text((std::istreambuf_iterator<char>(file)), {});
    // (the name, in brackets, can have anything in it)
    const auto close = text.rfind(')');
    if (close == std::string::npos) {
        return std::nullopt;
    }
    std::istringstream rest(text.substr(close + 1));
    const std::vector<std::string> fields((std::istream_iterator<std::string>(rest)), {});
    // the state is the third field of the line and the first one here
    constexpr std::size_t ParentField = 4 - 3;
    constexpr std::size_t GroupField = 5 - 3;
    constexpr std::size_t FlagsField = 9 - 3;
    constexpr std::size_t StartField = 22 - 3;
    if (fields.size() <= StartField) {
        return std::nullopt;
    }
    Stat stat;
    stat.parent = Pid(std::strtol(fields[ParentField].c_str(), nullptr, 10));
    stat.group = Pid(std::strtol(fields[GroupField].c_str(), nullptr, 10));
    stat.flags = std::strtoul(fields[FlagsField].c_str(), nullptr, 10);
    stat.start = std::strtoull(fields[StartField].c_str(), nullptr, 10);
    return stat;
}

std::string folder(Pid pid)
{
    return "/proc/" + std::to_string(pid);
}

std::vector<Pid> threads(Pid pid)
{
    std::vector<Pid> found;
    std::error_code error;
    for (std::filesystem::directory_iterator it(folder(pid) + "/task", error), end; !error && it != end; it.increment(error)) {
        found.push_back(Pid(std::strtol(it->path().filename().c_str(), nullptr, 10)));
    }
    return found;
}

class Descriptor
{
public:
    explicit Descriptor(int fd)
        : m_fd(fd)
    {
    }
    ~Descriptor()
    {
        if (m_fd >= 0) {
            close(m_fd);
        }
    }
    Descriptor(const Descriptor &) = delete;
    Descriptor &operator=(const Descriptor &) = delete;
    int get() const
    {
        return m_fd;
    }

private:
    int m_fd;
};

struct Slowed {
    unsigned long long start = 0;
    unsigned long long since = 0; // when it was slowed, in ticks as the start times
    bool lowered = false; // from then on a thread at SlowNice may only be born so
    std::map<Pid, std::pair<unsigned long long, int>> threads; // its start time, and the level it had
};
std::map<Pid, Slowed> slowed;
int nothing = -1; // /dev/null

const char *check(Pid pid, unsigned long long start)
{
    // (0 and negative numbers mean whole groups of processes; without the first process the computer stops)
    if (pid <= 1 || pid == getpid()) {
        return "protected";
    }
    const auto now = readStat(folder(pid) + "/stat");
    if (!now || now->start != start) {
        return "gone";
    }
    return now->flags & KernelThread ? "protected" : "done";
}

std::string sendSignal(Pid pid, unsigned long long start, const std::string &which)
{
    const int signal = which == "term" ? SIGTERM : which == "kill" ? SIGKILL : 0;
    if (!signal) {
        return "refused";
    }
    if (pid <= 1) {
        return "protected";
    }
    // (taken first and checked after: from then on it means that process alone)
    const Descriptor process(int(syscall(SYS_pidfd_open, pid, 0)));
    if (process.get() < 0) {
        return errno == ESRCH ? "gone" : "refused";
    }
    if (const std::string found = check(pid, start); found != "done") {
        return found;
    }
    if (syscall(SYS_pidfd_send_signal, process.get(), signal, nullptr, 0) != 0) {
        return errno == ESRCH ? "gone" : "refused";
    }
    return "done";
}

unsigned long long ticksNow()
{
    timespec now{};
    clock_gettime(CLOCK_BOOTTIME, &now);
    const auto ticks = static_cast<unsigned long long>(sysconf(_SC_CLK_TCK));
    return static_cast<unsigned long long>(now.tv_sec) * ticks + static_cast<unsigned long long>(now.tv_nsec) * ticks / 1000000000ULL;
}

// Does something to every thread, also to the ones started meanwhile.
template<typename Act>
std::string eachThread(Pid pid, unsigned long long start, const Act &act, const std::function<void()> &newLook = {})
{
    if (const std::string found = check(pid, start); found != "done") {
        return found;
    }
    bool done = false;
    bool refused = false;
    std::set<Pid> told;
    for (int look = 0; look < 4; ++look) {
        const auto now = readStat(folder(pid) + "/stat");
        if (!now || now->start != start) {
            break;
        }
        if (newLook) {
            newLook();
        }
        bool more = false;
        for (const Pid thread : threads(pid)) {
            if (!told.insert(thread).second) {
                continue;
            }
            more = true;
            if (act(thread)) {
                done = true;
            } else if (errno != ESRCH) {
                refused = true;
            }
        }
        if (!more) {
            break;
        }
    }
    return refused ? "refused" : done ? "done" : "gone";
}

std::string slow(Pid pid, unsigned long long start)
{
    Slowed &one = slowed[pid];
    if (one.start != start) {
        one = {start, ticksNow(), false, {}};
    }
    bool before = false; // whether something was lowered before this look at the threads
    const std::string found = eachThread(pid, start, [&](Pid thread) {
        errno = 0;
        const int level = getpriority(PRIO_PROCESS, id_t(thread));
        if (errno) {
            return false;
        }
        const auto stat = readStat(folder(pid) + "/task/" + std::to_string(thread) + "/stat");
        if (!stat) {
            errno = ESRCH;
            return false;
        }
        // (asked twice, the first level is the usual one)
        const auto known = one.threads.find(thread);
        const bool bornSlow = before && level == SlowNice;
        if ((known == one.threads.end() || known->second.first != stat->start) && !bornSlow) {
            one.threads.insert_or_assign(thread, std::pair(stat->start, level));
        }
        if (level >= SlowNice) {
            return true;
        }
        if (setpriority(PRIO_PROCESS, id_t(thread), SlowNice) != 0) {
            return false;
        }
        one.lowered = true;
        return true;
    }, [&] {
        before = one.lowered;
    });
    if (one.threads.empty()) {
        slowed.erase(pid);
    }
    return found;
}

// What a slowed process has started since was born as slow as it is.
void usualForItsOwn(Pid pid, const Slowed &one, int level)
{
    std::set<Pid> family{pid};
    for (bool more = true; more;) {
        more = false;
        std::error_code error;
        for (std::filesystem::directory_iterator it("/proc", error), end; !error && it != end; it.increment(error)) {
            const Pid other = Pid(std::strtol(it->path().filename().c_str(), nullptr, 10));
            if (other <= 1 || family.contains(other) || slowed.contains(other)) {
                continue;
            }
            const auto stat = readStat(folder(other) + "/stat");
            if (!stat || stat->start < one.since || (!family.contains(stat->parent) && !family.contains(stat->group))) {
                continue;
            }
            family.insert(other);
            more = true;
            eachThread(other, stat->start, [&](Pid thread) {
                errno = 0;
                const int now = getpriority(PRIO_PROCESS, id_t(thread));
                return errno == 0 && (now != SlowNice || setpriority(PRIO_PROCESS, id_t(thread), level) == 0);
            });
        }
    }
}

std::string usual(Pid pid, unsigned long long start)
{
    const auto it = slowed.find(pid);
    if (it == slowed.end() || it->second.start != start) {
        return "gone";
    }
    const Slowed one = it->second;
    slowed.erase(it);
    // (one started since by a slowed thread is as slow as that: it goes back to the level of the first of them)
    const int level = one.threads.contains(pid) ? one.threads.at(pid).second : one.threads.begin()->second.second;
    const std::string found = eachThread(pid, start, [&](Pid thread) {
        errno = 0;
        if (getpriority(PRIO_PROCESS, id_t(thread)) != SlowNice || errno) {
            return errno == 0; // somebody else has changed it since
        }
        const auto before = one.threads.find(thread);
        const auto stat = readStat(folder(pid) + "/task/" + std::to_string(thread) + "/stat");
        const bool same = before != one.threads.end() && stat && stat->start == before->second.first;
        return setpriority(PRIO_PROCESS, id_t(thread), same ? before->second.second : level) == 0;
    });
    if (one.lowered) {
        usualForItsOwn(pid, one, level);
    }
    return found;
}

std::string setCpus(Pid pid, unsigned long long start, const std::string &list)
{
    if (list.empty()) {
        return "refused";
    }
    // (the kernel leaves out the ones there are not)
    cpu_set_t *set = CPU_ALLOC(std::size_t(MostCpus));
    if (!set) {
        return "refused";
    }
    const std::size_t size = CPU_ALLOC_SIZE(std::size_t(MostCpus));
    CPU_ZERO_S(size, set);
    std::string answer;
    std::istringstream parts(list);
    for (std::string part; std::getline(parts, part, ',');) {
        int cpu = -1;
        const auto [end, error] = std::from_chars(part.data(), part.data() + part.size(), cpu);
        if (error != std::errc() || end != part.data() + part.size() || cpu < 0 || cpu >= MostCpus) {
            answer = "refused";
            break;
        }
        CPU_SET_S(std::size_t(cpu), size, set);
    }
    if (answer.empty()) {
        answer = eachThread(pid, start, [&](Pid thread) {
            return sched_setaffinity(thread, size, set) == 0;
        });
    }
    CPU_FREE(set);
    return answer;
}
}

int main()
{
    // (the window may be gone when the answer is written)
    std::signal(SIGPIPE, SIG_IGN);
    // Ctrl+C in the terminal the window was started from comes here too: as if the window had closed, so that what was
    // slowed still goes back. A flag would leave a moment, right before reading, when it is not looked at.
    nothing = open("/dev/null", O_RDONLY | O_CLOEXEC);
    struct sigaction over{};
    over.sa_handler = [](int) {
        const int error = errno;
        dup2(nothing, STDIN_FILENO);
        errno = error;
    };
    for (const int signal : {SIGINT, SIGHUP, SIGTERM}) {
        sigaction(signal, &over, nullptr);
    }
    std::cout << "ready" << std::endl;
    std::string line;
    for (char letter = 0; std::cin.get(letter);) {
        if (letter != '\n') {
            line += letter;
            if (line.size() > LongestLine) {
                break;
            }
            continue;
        }
        std::istringstream words(line);
        line.clear();
        std::string command;
        unsigned long long id = 0;
        Pid pid = 0;
        unsigned long long start = 0;
        if (!(words >> command >> id >> pid >> start) || start == 0) {
            break; // not from the window
        }
        std::string more;
        words >> more;
        const std::string answer = command == "signal" ? sendSignal(pid, start, more)
            : command == "slow"                        ? slow(pid, start)
            : command == "usual"                       ? usual(pid, start)
            : command == "cpus"                        ? setCpus(pid, start, more)
                                                       : "refused";
        std::cout << id << ' ' << answer << std::endl;
    }
    const auto left = slowed;
    for (const auto &[pid, one] : left) {
        usual(pid, one.start);
    }
    return 0;
}
