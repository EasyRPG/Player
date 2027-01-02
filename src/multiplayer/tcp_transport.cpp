#include "multiplayer/tcp_transport.h"
#include <algorithm>
#include <cerrno>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>

#ifndef _WIN32
#  include <arpa/inet.h>
#  include <fcntl.h>
#  include <netdb.h>
#  include <netinet/in.h>
#  include <netinet/tcp.h>
#  include <poll.h>
#  include <sys/socket.h>
#  include <sys/types.h>
#  include <unistd.h>
#endif

#ifndef MSG_NOSIGNAL
#  define MSG_NOSIGNAL 0
#endif

namespace Multiplayer {

void InitSocketSubsystem() {
#ifdef _WIN32
	static std::once_flag init_flag;
	std::call_once(init_flag, []() {
		WSADATA wsa_data{};
		::WSAStartup(MAKEWORD(2, 2), &wsa_data);
	});
#endif
}

void CloseSocket(NativeSocket sock) {
	if (sock == INVALID_NATIVE_SOCKET) return;
#ifdef _WIN32
	::closesocket(sock);
#else
	::close(sock);
#endif
}

void ShutdownSocket(NativeSocket sock) {
	if (sock == INVALID_NATIVE_SOCKET) return;
#ifdef _WIN32
	::shutdown(sock, SD_BOTH);
#else
	::shutdown(sock, SHUT_RDWR);
#endif
}

int LastSocketError() {
#ifdef _WIN32
	return ::WSAGetLastError();
#else
	return errno;
#endif
}

std::string FormatSocketError(int err) {
#ifdef _WIN32
	if (err == WSAECONNREFUSED) return "Connection refused";
	if (err == WSAENETUNREACH) return "Network unreachable";
	if (err == WSAEHOSTUNREACH) return "Host unreachable";
	if (err == WSAETIMEDOUT) return "Connection timed out";
	return "Socket error " + std::to_string(err);
#else
	return std::strerror(err);
#endif
}

bool FlushOutboundQueue(NativeSocket sock, std::deque<std::vector<uint8_t>>& queue, bool coalesce) {
	while (!queue.empty()) {
		std::vector<uint8_t> batch;
		const uint8_t* ptr = queue.front().data();
		size_t len = queue.front().size();
		if (coalesce && queue.size() > 1) {
			constexpr size_t kMaxBatchBytes = 65536u;
			size_t batch_len = 0, batch_count = 0;
			for (const auto& frame : queue) {
				if (batch_count > 0 && batch_len + frame.size() > kMaxBatchBytes) break;
				batch_len += frame.size();
				++batch_count;
			}
			batch.reserve(batch_len);
			for (size_t k = 0; k < batch_count; ++k) {
				batch.insert(batch.end(), queue[k].begin(), queue[k].end());
			}
			ptr = batch.data();
			len = batch.size();
		}
#ifdef _WIN32
		int n = ::send(sock, reinterpret_cast<const char*>(ptr), static_cast<int>(len), 0);
#else
		ssize_t n = ::send(sock, ptr, len, MSG_NOSIGNAL);
#endif
		// Treat send() == 0 as closed/failed immediately (avoid stale errno).
		if (n == 0) return false;
		if (n < 0) return IsWouldBlock(LastSocketError());
		size_t consumed = static_cast<size_t>(n);
		while (consumed > 0 && !queue.empty()) {
			auto& front = queue.front();
			if (consumed >= front.size()) {
				consumed -= front.size();
				queue.pop_front();
			} else {
				front.erase(front.begin(), front.begin() + static_cast<ptrdiff_t>(consumed));
				consumed = 0;
			}
		}
		if (static_cast<size_t>(n) < len) return true;
	}
	return true;
}

bool IsInterrupted(int err) {
#ifdef _WIN32
	return err == WSAEINTR;
#else
	return err == EINTR;
#endif
}

bool IsWouldBlock(int err) {
#ifdef _WIN32
	return err == WSAEWOULDBLOCK || err == WSAEINTR;
#else
	return err == EAGAIN || err == EWOULDBLOCK || err == EINTR;
#endif
}

bool SetSocketNonBlocking(NativeSocket sock, bool non_blocking) {
#ifdef _WIN32
	u_long mode = non_blocking ? 1 : 0;
	return ::ioctlsocket(sock, FIONBIO, &mode) == 0;
#else
	int flags = ::fcntl(sock, F_GETFL, 0);
	if (flags < 0) return false;
	if (non_blocking) flags |= O_NONBLOCK;
	else flags &= ~O_NONBLOCK;
	return ::fcntl(sock, F_SETFL, flags) == 0;
#endif
}

bool SetSocketNoDelay(NativeSocket sock) {
#ifdef SO_NOSIGPIPE
	int nosigpipe = 1;
	::setsockopt(sock, SOL_SOCKET, SO_NOSIGPIPE, reinterpret_cast<const char*>(&nosigpipe), sizeof(nosigpipe));
#endif
	int flag = 1;
	return ::setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&flag), sizeof(flag)) == 0;
}

int PollSockets(PollItem* items, size_t count, int timeout_ms) {
	if (count == 0) return 0;
	constexpr size_t kStack = 8;
#ifdef _WIN32
	using PollFd = WSAPOLLFD;
#else
	using PollFd = struct pollfd;
#endif
	PollFd stack_buf[kStack];
	std::vector<PollFd> heap_buf;
	PollFd* pfds = count > kStack ? (heap_buf.resize(count), heap_buf.data()) : stack_buf;
	for (size_t i = 0; i < count; ++i) {
		pfds[i].fd = items[i].fd;
		pfds[i].events = static_cast<short>((items[i].want_read ? POLLIN : 0) | (items[i].want_write ? POLLOUT : 0));
		pfds[i].revents = 0;
		items[i].rev_read = items[i].rev_write = items[i].rev_err = false;
	}
#ifdef _WIN32
	int pr = ::WSAPoll(pfds, static_cast<ULONG>(count), timeout_ms);
#else
	int pr = ::poll(pfds, static_cast<nfds_t>(count), timeout_ms);
#endif
	if (pr > 0) {
		for (size_t i = 0; i < count; ++i) {
			const short r = pfds[i].revents;
			items[i].rev_read = (r & POLLIN) != 0;
			items[i].rev_write = (r & POLLOUT) != 0;
			items[i].rev_err = (r & (POLLERR | POLLHUP | POLLNVAL)) != 0;
		}
	}
	return pr;
}

int RecvSocket(NativeSocket sock, uint8_t* buf, size_t len) {
#ifdef _WIN32
	return ::recv(sock, reinterpret_cast<char*>(buf), static_cast<int>(len), 0);
#else
	return static_cast<int>(::recv(sock, buf, len, 0));
#endif
}

NativeSocket ConnectTcpWithTimeout(
	const NetAddress& addr,
	std::chrono::milliseconds timeout,
	const std::atomic<bool>& cancel_flag,
	std::string& err_out)
{
	InitSocketSubsystem();
	err_out.clear();

#if defined(__wii__) || defined(__3DS__) || defined(__WIIU__)
	(void)addr; (void)timeout; (void)cancel_flag;
	err_out = "Multiplayer networking is not supported on this console platform";
	return INVALID_NATIVE_SOCKET;
#else
	auto deadline = std::chrono::steady_clock::now() + timeout;

	struct GaiState {
		std::mutex mu;
		std::condition_variable cv;
		bool done = false;
		bool abandoned = false;
		struct addrinfo* res = nullptr;
		std::string err;
	};
	auto st = std::make_shared<GaiState>();
	std::string host_copy = addr.host;
	std::string port_str = std::to_string(addr.port);

	std::thread([st, host_copy, port_str]() {
		struct addrinfo hints{};
		hints.ai_family = AF_UNSPEC;
		hints.ai_socktype = SOCK_STREAM;
		hints.ai_protocol = IPPROTO_TCP;
		struct addrinfo* res = nullptr;
		int gai = ::getaddrinfo(host_copy.c_str(), port_str.c_str(), &hints, &res);
		std::lock_guard<std::mutex> lk(st->mu);
		if (st->abandoned) {
			if (res) ::freeaddrinfo(res);
			return;
		}
		if (gai != 0 || !res) {
#ifdef _WIN32
			st->err = gai_strerrorA(gai);
#else
			st->err = gai_strerror(gai);
#endif
		} else {
			st->res = res;
		}
		st->done = true;
		st->cv.notify_all();
	}).detach();

	struct addrinfo* res = nullptr;
	{
		std::unique_lock<std::mutex> lk(st->mu);
		while (!st->done && !cancel_flag.load()) {
			auto now = std::chrono::steady_clock::now();
			if (now >= deadline) {
				st->abandoned = true;
				err_out = "DNS lookup timed out";
				return INVALID_NATIVE_SOCKET;
			}
			st->cv.wait_for(lk, std::chrono::milliseconds(25));
		}
		if (cancel_flag.load()) {
			st->abandoned = true;
			err_out = "Cancelled";
			return INVALID_NATIVE_SOCKET;
		}
		if (!st->res) {
			err_out = st->err.empty() ? "DNS lookup failed" : st->err;
			return INVALID_NATIVE_SOCKET;
		}
		res = st->res;
		st->res = nullptr;
	}

	NativeSocket connected = INVALID_NATIVE_SOCKET;
	int last_so_err = 0;
	for (struct addrinfo* rp = res; rp != nullptr && !cancel_flag.load(); rp = rp->ai_next) {
		auto now = std::chrono::steady_clock::now();
		if (now >= deadline) {
			err_out = "Connection timed out";
			break;
		}
		// Give each candidate address its own slice so a blackholed IPv6 AAAA does not starve IPv4.
		auto slice_end = std::min(deadline, now + std::chrono::milliseconds(rp->ai_next ? 2500 : 6000));

		NativeSocket s = ::socket(rp->ai_family, rp->ai_socktype, rp->ai_protocol);
		if (s == INVALID_NATIVE_SOCKET) continue;
		SetSocketNonBlocking(s, true);

#ifdef _WIN32
		int rc = ::connect(s, rp->ai_addr, static_cast<int>(rp->ai_addrlen));
#else
		int rc = ::connect(s, rp->ai_addr, rp->ai_addrlen);
#endif
		if (rc == 0) {
			connected = s;
			break;
		}

		int err = LastSocketError();
#ifdef _WIN32
		bool in_progress = (err == WSAEWOULDBLOCK || err == WSAEINPROGRESS);
#else
		bool in_progress = (err == EINPROGRESS || err == EWOULDBLOCK);
#endif
		if (!in_progress) {
			last_so_err = err;
			CloseSocket(s);
			continue;
		}

		while (!cancel_flag.load()) {
			now = std::chrono::steady_clock::now();
			if (now >= slice_end) break;
			int wait_ms = static_cast<int>(std::min<int64_t>(
				50, std::chrono::duration_cast<std::chrono::milliseconds>(slice_end - now).count()));
			PollItem pi{s, false, true};
			int pr = PollSockets(&pi, 1, std::max(1, wait_ms));
			if (pr > 0) {
				int so_err = 0;
				socklen_t len = sizeof(so_err);
				if (::getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&so_err), &len) == 0 && so_err == 0) {
					connected = s;
				} else {
					last_so_err = so_err;
				}
				break;
			}
			if (pr < 0 && !IsInterrupted(LastSocketError())) {
				last_so_err = LastSocketError();
				break;
			}
		}

		if (connected != INVALID_NATIVE_SOCKET) break;
		CloseSocket(s);
	}

	::freeaddrinfo(res);
	if (connected == INVALID_NATIVE_SOCKET && err_out.empty()) {
		if (cancel_flag.load()) err_out = "Cancelled";
		else if (last_so_err != 0) err_out = FormatSocketError(last_so_err);
		else err_out = "Failed to connect";
	}
	if (connected != INVALID_NATIVE_SOCKET) {
		SetSocketNoDelay(connected);
	}
	return connected;
#endif
}

WakeupSignal::~WakeupSignal() {
	Close();
}

bool WakeupSignal::Init() {
	Close();
	InitSocketSubsystem();
#if defined(__3DS__) || defined(__wii__) || defined(__WIIU__)
	return false;
#elif defined(_WIN32)
	NativeSocket listener = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (listener == INVALID_NATIVE_SOCKET) return false;

	sockaddr_in addr{};
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	addr.sin_port = 0;

	if (::bind(listener, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || ::listen(listener, 1) != 0) {
		CloseSocket(listener);
		return false;
	}
	int alen = sizeof(addr);
	if (::getsockname(listener, reinterpret_cast<sockaddr*>(&addr), &alen) != 0) {
		CloseSocket(listener);
		return false;
	}

	NativeSocket w = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (w == INVALID_NATIVE_SOCKET) {
		CloseSocket(listener);
		return false;
	}
	SetSocketNonBlocking(w, true);
	int rc = ::connect(w, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
	if (rc != 0) {
		int err = LastSocketError();
		if (err != WSAEWOULDBLOCK && err != WSAEINPROGRESS) {
			CloseSocket(w);
			CloseSocket(listener);
			return false;
		}
	}
	PollItem api{listener, true, false};
	if (PollSockets(&api, 1, 1000) <= 0) {
		CloseSocket(w);
		CloseSocket(listener);
		return false;
	}
	NativeSocket r = ::accept(listener, nullptr, nullptr);
	CloseSocket(listener);
	if (r == INVALID_NATIVE_SOCKET) {
		CloseSocket(w);
		return false;
	}
	SetSocketNonBlocking(r, true);
	SetSocketNoDelay(w);
	r_fd = r;
	w_fd = w;
	return true;
#else
	int fds[2]{-1, -1};
	if (::pipe(fds) != 0) return false;
#ifdef FD_CLOEXEC
	::fcntl(fds[0], F_SETFD, FD_CLOEXEC);
	::fcntl(fds[1], F_SETFD, FD_CLOEXEC);
#endif
	SetSocketNonBlocking(fds[0], true);
	SetSocketNonBlocking(fds[1], true);
	r_fd = fds[0];
	w_fd = fds[1];
	return true;
#endif
}

void WakeupSignal::Close() {
	if (r_fd != INVALID_NATIVE_SOCKET) {
		CloseSocket(r_fd);
		r_fd = INVALID_NATIVE_SOCKET;
	}
	if (w_fd != INVALID_NATIVE_SOCKET) {
		CloseSocket(w_fd);
		w_fd = INVALID_NATIVE_SOCKET;
	}
}

void WakeupSignal::Notify() {
	if (w_fd == INVALID_NATIVE_SOCKET) return;
	const uint8_t byte = 1;
#ifdef _WIN32
	::send(w_fd, reinterpret_cast<const char*>(&byte), 1, 0);
#else
	ssize_t unused = ::write(w_fd, &byte, 1);
	(void)unused;
#endif
}

void WakeupSignal::Drain() {
	if (r_fd == INVALID_NATIVE_SOCKET) return;
	uint8_t buf[64];
	while (true) {
#ifdef _WIN32
		int n = RecvSocket(r_fd, buf, sizeof(buf));
#else
		ssize_t n = ::read(r_fd, buf, sizeof(buf));
#endif
		if (n <= 0) break;
	}
}

} // namespace Multiplayer
