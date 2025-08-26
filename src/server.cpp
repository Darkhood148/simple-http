#include <iostream>
#include <cstdlib>
#include <string>
#include <cstring>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <sstream>
#include <fstream>
#include <thread>

std::string dir;

void parse_client_request(int client_fd) {
  // Parse Request Bytes
  size_t buffer_size = 128;
  auto *buffer = new char[buffer_size];
  const ssize_t s = recv(client_fd, buffer, buffer_size - 1, 0);

  if (s < 0) {
    std::cerr << "recv failed\n";
    close(client_fd);
    exit(1);
  }
  buffer[s] = '\0';

  std::string request(buffer, s);
  std::istringstream request_stream(request);
  std::string method, path;
  request_stream >> method >> path;

  std::cout << method << " " << path << "\n";
  delete[] buffer;

  // Send response
  std::string msg;
  if (method == "GET" && path == "/") {
    msg = "HTTP/1.1 200 OK\r\n\r\n";
  } else if (method == "GET" && path.starts_with("/echo/")) {
    std::string echo = path.substr(sizeof("/echo/") - 1);
    std::cout << echo << "\n";
    msg = "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: " + std::to_string(echo.size()) + "\r\n\r\n" + echo;
  } else if (method == "GET" && path == "/user-agent") {
    std::string read;
    while (request_stream >> read) {
      if (read == "User-Agent:") {
        break;
      }
    }
    std::string uagent;
    request_stream >> uagent;
    std::cout << uagent << "\n";
    msg = "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: " + std::to_string(uagent.size()) + "\r\n\r\n" + uagent;
  } else if (method == "GET" && path.starts_with("/files/")) {
    std::string filename = path.substr(sizeof("/files/") - 1);
    std::string filepath = dir + filename;
    std::cout << filepath << "\n";
    if (std::ifstream file(filepath); !file) {
      msg = "HTTP/1.1 404 Not Found\r\n\r\n";
    } else {
      std::ostringstream buf;
      buf << file.rdbuf();
      std::string contents = buf.str();
      msg = "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: " + std::to_string(contents.size()) + "\r\n\r\n" + contents;
    }
  } else {
    msg = "HTTP/1.1 404 Not Found\r\n\r\n";
  }

  send(client_fd, msg.c_str(), msg.size(), 0);

  // Close the server
  close(client_fd);
}

int main(int argc, char **argv) {
  // Flush after every std::cout / std::cerr
  std::cout << std::unitbuf;
  std::cerr << std::unitbuf;

  if (argc > 1 && strcmp(argv[1], "--directory") == 0) {
    dir = argv[2];
    std::cout << "LFG " << dir << "\n";
  }
  
  // You can use print statements as follows for debugging, they'll be visible when running tests.
  std::cout << "Logs from your program will appear here!\n";

  // Uncomment this block to pass the first stage
  //
  int server_fd = socket(AF_INET, SOCK_STREAM, 0);
  if (server_fd < 0) {
   std::cerr << "Failed to create server socket\n";
   return 1;
  }

  // Since the tester restarts your program quite often, setting SO_REUSEADDR
  // ensures that we don't run into 'Address already in use' errors
  int reuse = 1;
  if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) < 0) {
    std::cerr << "setsockopt failed\n";
    return 1;
  }

  struct sockaddr_in server_addr;
  server_addr.sin_family = AF_INET;
  server_addr.sin_addr.s_addr = INADDR_ANY;
  server_addr.sin_port = htons(4221);

  if (bind(server_fd, (struct sockaddr *) &server_addr, sizeof(server_addr)) != 0) {
    std::cerr << "Failed to bind to port 4221\n";
    return 1;
  }

  int connection_backlog = 5;
  if (listen(server_fd, connection_backlog) != 0) {
    std::cerr << "listen failed\n";
    return 1;
  }

  while (true) {
    struct sockaddr_in client_addr;
    int client_addr_len = sizeof(client_addr);

    std::cout << "Waiting for a client to connect...\n";

    int client_fd = accept(server_fd, (struct sockaddr *) &client_addr, (socklen_t *) &client_addr_len);
    std::cout << "Client connected\n";

    std::thread t(parse_client_request, client_fd);
    t.detach();  // Let the thread run independently
  }
  close(server_fd);
  return 0;
}

