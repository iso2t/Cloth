// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <backend/clang_driver.hpp>

#include <cerrno>
#include <cstdlib>
#include <system_error>

#include <cde/cloth_diagnostic.hpp>
#include <file/source_file.hpp>
#ifdef _WIN32
#		include <process.h>
#else
#		include <spawn.h>
#		include <sys/wait.h>
extern char **environ;
#endif

namespace backend::detail {
		namespace fs = std::filesystem;

#ifdef _WIN32
		// The Windows CRT joins _wspawnvp arguments into one command line. Encode each
		// argument so the child's CRT reconstructs the original string, including a trailing slash.
		static std::wstring quoteArgument (const std::wstring &argument) {
				std::wstring quoted  = L"\"";
				std::size_t  slashes = 0;
				for (wchar_t ch : argument) {
						if (ch == L'\\') {
								++slashes;
								continue;
						}
						quoted.append(ch == L'"' ? 2 * slashes + 1 : slashes, L'\\');
						quoted += ch;
						slashes = 0;
				}
				quoted.append(slashes * 2, L'\\');
				return quoted + L'"';
		}
#endif

		void runClang (const std::vector<fs::path> &arguments) {
				int error  = 0;
				int status = 0;
#ifdef _WIN32
				const wchar_t            *configured = _wgetenv(L"CLOTH_CLANG");
				const fs::path            driver     = configured && *configured ? configured : L"clang";
				std::vector<std::wstring> quoted{ quoteArgument(driver.native()) };
				for (const auto &arg : arguments) quoted.push_back(quoteArgument(arg.native()));
				std::vector<const wchar_t *> argv;
				for (const auto &arg : quoted) argv.push_back(arg.c_str());
				argv.push_back(nullptr);
				status = static_cast<int>(_wspawnvp(_P_WAIT, driver.c_str(), argv.data()));
				if (status == -1) error = errno;
#else
				const char         *configured = std::getenv("CLOTH_CLANG");
				const fs::path      driver     = configured && *configured ? configured : "clang";
				std::vector<char *> argv{ const_cast<char *>(driver.c_str()) };
				for (const auto &arg : arguments) argv.push_back(const_cast<char *>(arg.c_str()));
				argv.push_back(nullptr);
				pid_t pid;
				error = posix_spawnp(&pid, driver.c_str(), nullptr, nullptr, argv.data(), environ);
				if (!error) {
						int   waitStatus;
						pid_t waited;
						do {
								waited = waitpid(pid, &waitStatus, 0);
						} while (waited < 0 && errno == EINTR);
						if (waited < 0)
								error = errno;
						else
								status = WIFEXITED(waitStatus) ? WEXITSTATUS(waitStatus) : 128 + WTERMSIG(waitStatus);
				}
#endif
				if (error)
						throw cde::ClothDiagnostic(cde::DiagnosticCode::CInteropToolchain,
						                           "Could not run C compiler '" + cloth::pathUtf8(driver) + "': " + std::generic_category().message(error), {},
						                           "Set CLOTH_CLANG to a Clang executable matching the compiler's LLVM installation");
				if (status)
						throw cde::ClothDiagnostic(cde::DiagnosticCode::CInteropToolchain, "Clang failed while compiling C interop (exit " + std::to_string(status) + ")");
		}
}
