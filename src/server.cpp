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
#include <map>
#include <thread>
#include <zlib.h>

std::string dir;

int compressToGzip(const char* input, int inputSize, char* output, int outputSize)
{
  z_stream zs;
  zs.zalloc = Z_NULL;
  zs.zfree = Z_NULL;
  zs.opaque = Z_NULL;
  zs.avail_in = (uInt)inputSize;
  zs.next_in = (Bytef *)input;
  zs.avail_out = (uInt)outputSize;
  zs.next_out = (Bytef *)output;

  deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, 15 | 16, 8, Z_DEFAULT_STRATEGY);
  deflate(&zs, Z_FINISH);
  deflateEnd(&zs);
  return zs.total_out;
}

void parse_http(const std::string &request, std::string &method, std::string &path, std::string &protocol,
                std::pmr::map<std::string, std::string> &headers, std::string &body) {
  std::istringstream request_stream(request);

  // Break down http request line by line
  request_stream >> method >> path >> protocol;
  request_stream.ignore(std::numeric_limits<std::streamsize>::max(), '\n');

  std::string line;
  while (std::getline(request_stream, line)) {
    if (line.empty() || line == "\r") {
      break;
    }

    if (!line.empty() && line.ends_with('\r')) {
      line.pop_back();
    }

    auto pos = line.find(':');
    if (pos != std::string::npos) {
      std::string key = line.substr(0, pos);
      std::string value = line.substr(pos + 1);
      if (!value.empty() && value[0] == ' ')
        value.erase(0, 1); // trim leading space
      headers[key] = value;
    }
  }

  auto it = headers.find("Content-Length");
  if (it != headers.end()) {
    int length = std::stoi(it->second);
    body.resize(length);
    request_stream.read(&body[0], length);
  }
}

std::string create_response(std::string protocol = "HTTP/1.1", int status_code = 200, std::string msg = "OK",
                     std::pmr::map<std::string, std::string> headers = {}, std::string body = "") {
  msg = protocol + " " + std::to_string(status_code) + " " + msg + "\r\n";
  for (const auto &[key, value] : headers) {
    msg += key + ": " + value + "\r\n";
  }
  msg += "\r\n";
  msg += body;
  return msg;
}

void parse_client_request(int client_fd) {
  // Parse Request Bytes
  size_t buffer_size = 256;
  auto *buffer = new char[buffer_size];
  const ssize_t s = recv(client_fd, buffer, buffer_size - 1, 0);

  if (s < 0) {
    std::cerr << "recv failed\n";
    close(client_fd);
    exit(1);
  }
  buffer[s] = '\0';

  std::string request(buffer, s);
  std::string method, path, protocol, body;
  std::pmr::map<std::string, std::string> headers;
  parse_http(request, method, path, protocol, headers, body);

  delete[] buffer;
  std::cout << method << " " << path << " " << protocol << " " << body << std::endl;

  // Send response
  std::string msg;
  if (method == "GET" && path == "/") {
    msg = create_response();
  } else if (method == "GET" && path.starts_with("/echo/")) {
    std::string echo = path.substr(sizeof("/echo/") - 1);
    std::cout << echo << "\n";
    std::pmr::map<std::string, std::string> response_headers;
    response_headers["Content-Type"] = "text/plain";
    response_headers["Content-Length"] = std::to_string(echo.size());
    std::string response_body = echo;
    if (!headers["Accept-Encoding"].empty()) {
      std::stringstream ss(headers["Accept-Encoding"]);
      std::string t;
      char del = ',';
      while (getline(ss, t, del)) {
        std::cout << t << "\n";
        if (t[0] == ' ') {
          t.erase(0, 1);
        }
        if (t == "gzip") {
          response_headers["Content-Encoding"] = "gzip";
          break;
        }
      }
      if (response_headers["Content-Encoding"] == "gzip") {
        char compressed[buffer_size];
        int compressed_size = compressToGzip(echo.c_str(), echo.size(), compressed, buffer_size);
        response_body.assign(compressed, compressed_size);
        response_headers["Content-Length"] = std::to_string(response_body.size());
      }
    }
    msg = create_response("HTTP/1.1", 200, "OK", response_headers, response_body);
  } else if (method == "GET" && path == "/user-agent") {
    std::pmr::map<std::string, std::string> response_headers;
    const std::string response_body = headers["User-Agent"];
    response_headers["Content-Type"] = "text/plain";
    response_headers["Content-Length"] = std::to_string(response_body.size());
    msg = create_response("HTTP/1.1", 200, "OK", response_headers, response_body);
  } else if (method == "GET" && path.starts_with("/files/")) {
    std::string filename = path.substr(sizeof("/files/") - 1);
    std::string filepath = dir + filename;
    std::cout << filepath << "\n";
    if (std::ifstream file(filepath); !file) {
      msg = create_response("HTTP/1.1", 404, "Not Found");
    } else {
      std::ostringstream buf;
      buf << file.rdbuf();
      std::string contents = buf.str();
      std::pmr::map<std::string, std::string> response_headers;
      response_headers["Content-Type"] = "application/octet-stream";
      response_headers["Content-Length"] = std::to_string(contents.size());
      msg = create_response("HTTP/1.1", 200, "OK", response_headers, contents);
    }
  } else if (method == "POST" && path.starts_with("/files/")) {
    std::string filename = path.substr(sizeof("/files/") - 1);
    std::string filepath = dir + filename;

    std::ofstream file(filepath);
    if (!file) {
      std::cerr << "Error: Could not open file " << filepath << "\n";
      return;
    }
    file << body;
    msg = create_response("HTTP/1.1", 201, "Created");
  } else {
    msg = create_response("HTTP/1.1", 404, "Not Found");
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
    t.detach(); // Let the thread run independently
  }
  close(server_fd);
  return 0;
}

