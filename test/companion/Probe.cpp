// Test adapter only: connects exclusively to a disposable loopback server.
#include <arpa/inet.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <iostream>
#include <sstream>
#include <string>

#include "companion/SatelliteSession.h"

int main() {
  int fd = -1, columns = 2, rows = 3;
  bool zero = false;
  companion::Session session(
      [](void* context, const char* text, size_t n) {
        int socket = *static_cast<int*>(context);
        std::cout << "TX " << std::string(text, n) << std::flush;
        return ::send(socket, text, n, 0) == static_cast<ssize_t>(n);
      },
      &fd);
  std::string pending, input;
  auto connect = [&] {
    fd = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(17622);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address))) std::exit(2);
    session.connect("crosshatch-isolated-test", columns, zero, rows);
    pending.clear();
  };
  connect();
  auto ping = std::chrono::steady_clock::now();
  for (;;) {
    pollfd fds[] = {{fd, POLLIN, 0}, {STDIN_FILENO, POLLIN, 0}};
    poll(fds, 2, 20);
    if (fds[0].revents & POLLIN) {
      char data[4096];
      int n = recv(fd, data, sizeof(data), 0);
      if (n <= 0) return 2;
      for (int i = 0; i < n; ++i) {
        if (data[i] == '\n') {
          if (!pending.empty() && pending.back() == '\r') pending.pop_back();
          if (pending.find("BITMAP=") != pending.npos) return 4;
          std::cout << "RX " << pending << std::endl;
          session.line(pending);
          pending.clear();
        } else
          pending += data[i];
        if (pending.size() > 4096) return 3;
      }
    }
    if (fds[1].revents & POLLIN) {
      char c;
      if (read(STDIN_FILENO, &c, 1) <= 0) break;
      if (c != '\n') {
        input += c;
        continue;
      }
      std::istringstream command(input);
      std::string op;
      command >> op;
      if (op == "PRESS") {
        int key;
        command >> key;
        session.press(key);
      }
      if (op == "RELEASE") session.release();
      if (op == "NEXT") session.changePage(true);
      if (op == "PREV") session.changePage(false);
      if (op == "LAYOUT") {
        command >> columns >> zero >> rows;
        session.close();
        close(fd);
        connect();
      }
      if (op == "DROP") {
        session.disconnect();
        close(fd);
        connect();
      }
      if (op == "QUIT") {
        session.close();
        break;
      }
      if (op == "STATE") {
        std::cout << "STATE " << int(session.state()) << ' ' << session.page() << ' ' << session.columns() << ' ';
        for (int i = 0; i < session.count(); ++i) std::cout << (session.keyReady(i) ? '1' : '0');
        std::cout << std::endl;
      }
      if (op == "LABEL") {
        int key;
        command >> key;
        std::cout << "LABEL " << session.label(key) << std::endl;
      }
      input.clear();
    }
    if (std::chrono::steady_clock::now() - ping > std::chrono::seconds(2)) {
      ::send(fd, "PING\n", 5, 0);
      ping = std::chrono::steady_clock::now();
    }
  }
  close(fd);
}
