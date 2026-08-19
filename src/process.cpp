#include "process.h"

#include "error.h"
#include "util.h"

#include <cerrno>
#include <cstring>
#include <iostream>
#include <sys/wait.h>
#include <unistd.h>

namespace so2a {

void run_process(const std::vector<std::string> &arguments, bool verbose) {
    if (arguments.empty() || arguments.front().empty()) {
        throw Error("internal error: attempted to execute an empty command");
    }
    if (verbose) {
        std::cerr << "+ " << shell_display(arguments) << '\n';
    }
    const pid_t child = ::fork();
    if (child < 0) {
        throw Error("cannot create child process: " +
                    std::string(std::strerror(errno)));
    }
    if (child == 0) {
        std::vector<char *> argv;
        argv.reserve(arguments.size() + 1);
        for (const auto &argument : arguments) {
            argv.push_back(const_cast<char *>(argument.c_str()));
        }
        argv.push_back(nullptr);
        ::execvp(argv.front(), argv.data());
        const int saved_errno = errno;
        const std::string message =
            "so2a: cannot execute '" + arguments.front() + "': " +
            std::strerror(saved_errno) + "\n";
        const ssize_t ignored =
            ::write(STDERR_FILENO, message.data(), message.size());
        (void)ignored;
        _exit(127);
    }

    int status = 0;
    while (::waitpid(child, &status, 0) < 0) {
        if (errno != EINTR) {
            throw Error("cannot wait for child process: " +
                        std::string(std::strerror(errno)));
        }
    }
    if (WIFEXITED(status) && WEXITSTATUS(status) == 0) {
        return;
    }
    std::string result;
    if (WIFEXITED(status)) {
        result = "exit status " + std::to_string(WEXITSTATUS(status));
    } else if (WIFSIGNALED(status)) {
        result = "signal " + std::to_string(WTERMSIG(status));
    } else {
        result = "an unknown failure";
    }
    throw Error("command failed with " + result + ": " +
                shell_display(arguments));
}

} // namespace so2a
