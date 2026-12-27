#include "router_port.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <string_view>

namespace gtav::online {

using net::Clock;
using net::Ms;

namespace {

constexpr Ms kSearchFor(1500), kAnswerWithin(4000), kStep(100);
constexpr int kSearches = 2, kPortsToTry = 4, kOnlyForever = 725;
constexpr size_t kLongest = 128 * 1024;

std::string Lower(std::string_view text) {
  std::string low(text);
  std::ranges::transform(low, low.begin(), [](unsigned char c) { return char(std::tolower(c)); });
  return low;
}

std::string_view Trim(std::string_view text) {
  constexpr std::string_view kBlank = " \t\r\n";
  const size_t first = text.find_first_not_of(kBlank);
  return first == std::string_view::npos ? std::string_view() : text.substr(first, text.find_last_not_of(kBlank) - first + 1);
}

std::string_view Between(std::string_view text, std::string_view open, std::string_view close) {
  const size_t from = text.find(open);
  if (from == std::string_view::npos) return {};
  const size_t start = from + open.size(), end = text.find(close, start);
  return end == std::string_view::npos ? std::string_view() : Trim(text.substr(start, end - start));
}

std::string_view Header(std::string_view head, std::string_view name) {
  while (!head.empty()) {
    const size_t end = std::min(head.find('\n'), head.size());
    const std::string_view line = head.substr(0, end);
    if (const size_t colon = line.find(':'); colon != std::string_view::npos && Lower(Trim(line.substr(0, colon))) == name)
      return Trim(line.substr(colon + 1));
    head.remove_prefix(std::min(end + 1, head.size()));
  }
  return {};
}

std::string Unchunk(std::string_view body) {
  std::string whole;
  for (size_t end; (end = body.find("\r\n")) != std::string_view::npos;) {
    const size_t size = std::strtoul(std::string(body.substr(0, end)).c_str(), nullptr, 16);
    if (!size || size > body.size() - end - 2) break;
    whole += body.substr(end + 2, size);
    body.remove_prefix(std::min(end + 2 + size + 2, body.size()));
  }
  return whole;
}

std::string PortArguments(uint16_t outside) {
  return "<NewRemoteHost></NewRemoteHost><NewExternalPort>" + std::to_string(outside) +
         "</NewExternalPort><NewProtocol>UDP</NewProtocol>";
}

bool InThisHome(uint32_t ip) { return net::IsPrivate(ip) && ip != 0; }

}  // namespace

RouterPort::RouterPort(uint16_t port, Search search) : port_(port), search_(search), thread_([this] { Run(); }) {}

RouterPort::~RouterPort() {
  stop_ = true;
  thread_.join();
}

std::optional<uint16_t> RouterPort::Opened() const {
  const uint16_t port = opened_;
  return port ? std::optional(port) : std::nullopt;
}

void RouterPort::Run() {
  const auto router = Find();
  if (!router) {
    if (!stop_) REXSYS_INFO("[online] the router does not offer to open a port (UPnP is off there?)");
    return;
  }
  for (int next = 0; next < kPortsToTry && !stop_ && !opened_; ++next)
    if (Forward(*router, uint16_t(port_ + next))) opened_ = uint16_t(port_ + next);
  REXSYS_INFO("[online] the router {}", opened_ ? "opened a port for the friend" : "refused to open a port");
  for (auto renew = Clock::now() + std::chrono::seconds(lease_ / 2); !stop_; std::this_thread::sleep_for(kStep)) {
    if (!opened_ || !lease_ || Clock::now() < renew) continue;
    Forward(*router, opened_);
    renew = Clock::now() + std::chrono::seconds(lease_ / 2);
  }
  if (opened_) Close(*router);
}

std::optional<RouterPort::Router> RouterPort::Find() const {
  const net::Socket socket(::socket(AF_INET, SOCK_DGRAM, 0));
  if (!socket.valid()) return std::nullopt;
  const sockaddr_in to = net::Address(search_.ip, search_.port);
  for (int round = 0; round < kSearches; ++round) {
    for (const char* what : {"device:InternetGatewayDevice:1", "device:InternetGatewayDevice:2"}) {
      const std::string search = std::string("M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\n") +
                                 "MX: 1\r\nST: urn:schemas-upnp-org:" + what + "\r\n\r\n";
      sendto(socket.get(), search.data(), search.size(), 0, reinterpret_cast<const sockaddr*>(&to), sizeof(to));
    }
    for (const auto end = Clock::now() + kSearchFor; Clock::now() < end && !stop_;) {
      if (!net::PollFd(socket.get(), POLLIN, int(std::min<int64_t>(net::LeftMs(end), kStep.count())))) continue;
      std::array<char, 2048> reply;
      sockaddr_in from{};
      net::SockLen size = sizeof(from);
      const ssize_t got = recvfrom(socket.get(), reply.data(), reply.size(), 0, reinterpret_cast<sockaddr*>(&from), &size);
      if (got <= 0) continue;
      Router where;
      where.ip = ntohl(from.sin_addr.s_addr);
      const std::string location(Header({reply.data(), size_t(got)}, "location"));
      const std::string start = "http://" + net::Ip(where.ip) + ":";
      if (!InThisHome(where.ip) || !location.starts_with(start)) continue;
      const size_t slash = std::min(location.find('/', start.size()), location.size());
      where.port = uint16_t(std::atoi(location.c_str() + start.size()));
      where.path = slash < location.size() ? location.substr(slash) : "/";
      if (auto router = Describe(where)) return router;
    }
  }
  return std::nullopt;
}

std::optional<RouterPort::Router> RouterPort::Describe(const Router& where) const {
  const Answer page = Http(where, "GET", "", "");
  if (page.status != 200) return std::nullopt;
  std::string_view rest = page.body;
  for (std::string_view service; !(service = Between(rest, "<service>", "</service>")).empty();
       rest.remove_prefix(size_t(service.data() + service.size() - rest.data()))) {
    const std::string_view type = Between(service, "<serviceType>", "</serviceType>");
    std::string_view control = Between(service, "<controlURL>", "</controlURL>");
    if (type.find(":WANIPConnection:") == std::string_view::npos && type.find(":WANPPPConnection:") == std::string_view::npos)
      continue;
    Router router = where;
    const std::string start = "http://" + net::Ip(where.ip) + ":";
    if (control.starts_with(start)) {
      router.port = uint16_t(std::atoi(std::string(control.substr(start.size())).c_str()));
      control.remove_prefix(std::min(control.find('/', start.size()), control.size()));
    }
    if (control.empty() || control.find("://") != std::string_view::npos) continue;
    router.path = (control.front() == '/' ? "" : "/") + std::string(control);
    router.service = type;
    return router;
  }
  return std::nullopt;
}

RouterPort::Answer RouterPort::Http(const Router& router, const std::string& method, const std::string& headers,
                                    const std::string& body) const {
  Answer answer;
  const net::Socket socket(::socket(AF_INET, SOCK_STREAM, 0));
  if (!socket.valid() || !net::SetBlocking(socket.get(), false)) return answer;
#ifdef SO_NOSIGPIPE
  const int quiet = 1;
  setsockopt(socket.get(), SOL_SOCKET, SO_NOSIGPIPE, &quiet, sizeof(quiet));
#endif
  const auto end = Clock::now() + kAnswerWithin;
  const sockaddr_in to = net::Address(router.ip, router.port);
  if (connect(socket.get(), reinterpret_cast<const sockaddr*>(&to), sizeof(to)) != 0 && !net::InProgress()) return answer;
  std::string request = method + " " + router.path + " HTTP/1.1\r\nHost: " + net::Ip(router.ip) + ":" +
                        std::to_string(router.port) + "\r\nConnection: close\r\nContent-Length: " + std::to_string(body.size()) +
                        "\r\n" + headers + "\r\n" + body;
  while (!request.empty()) {
    if (!net::PollFd(socket.get(), POLLOUT, net::LeftMs(end))) return answer;
    const ssize_t sent = send(socket.get(), request.data(), request.size(), 0);
    if (sent < 0 && !net::InProgress()) return answer;
    if (sent > 0) request.erase(0, size_t(sent));
  }
  sockaddr_in here{};
  net::SockLen size = sizeof(here);
  if (getsockname(socket.get(), reinterpret_cast<sockaddr*>(&here), &size) == 0) answer.here = ntohl(here.sin_addr.s_addr);
  std::string reply;
  size_t head = std::string::npos, whole = kLongest;
  while (reply.size() < whole && net::PollFd(socket.get(), POLLIN, net::LeftMs(end))) {
    std::array<char, 4096> part;
    const ssize_t got = recv(socket.get(), part.data(), part.size(), 0);
    if (got < 0 && net::InProgress()) continue;
    if (got <= 0) break;
    reply.append(part.data(), size_t(got));
    if (head != std::string::npos || (head = reply.find("\r\n\r\n")) == std::string::npos) continue;
    if (const std::string length(Header(std::string_view(reply).substr(0, head), "content-length")); !length.empty())
      whole = std::min<size_t>(kLongest, head + 4 + std::strtoul(length.c_str(), nullptr, 10));
  }
  if (head == std::string::npos || !reply.starts_with("HTTP/1.") || reply.size() > kLongest) return answer;
  answer.status = std::atoi(reply.c_str() + sizeof("HTTP/1.1"));
  answer.body = reply.substr(head + 4);
  if (Lower(Header(std::string_view(reply).substr(0, head), "transfer-encoding")) == "chunked") answer.body = Unchunk(answer.body);
  return answer;
}

RouterPort::Answer RouterPort::Ask(const Router& router, const std::string& action, const std::string& arguments) const {
  const std::string body = "<?xml version=\"1.0\"?>\r\n<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
                           "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:" + action +
                           " xmlns:u=\"" + router.service + "\">" + arguments + "</u:" + action + "></s:Body></s:Envelope>\r\n";
  return Http(router, "POST", "Content-Type: text/xml; charset=\"utf-8\"\r\nSOAPAction: \"" + router.service + "#" + action + "\"\r\n",
              body);
}

bool RouterPort::Forward(const Router& router, uint16_t outside) {
  const Answer hello = Ask(router, "GetExternalIPAddress", "");
  if (!hello.here) return false;
  for (;;) {
    const Answer answer = Ask(router, "AddPortMapping",
                              PortArguments(outside) + "<NewInternalPort>" + std::to_string(port_) + "</NewInternalPort><NewInternalClient>" +
                                  net::Ip(hello.here) + "</NewInternalClient><NewEnabled>1</NewEnabled>" +
                                  "<NewPortMappingDescription>game</NewPortMappingDescription><NewLeaseDuration>" +
                                  std::to_string(lease_) + "</NewLeaseDuration>");
    if (answer.status == 200) return true;
    const int error = std::atoi(std::string(Between(answer.body, "<errorCode>", "</errorCode>")).c_str());
    if (error != kOnlyForever || !lease_) return false;
    lease_ = 0;
  }
}

void RouterPort::Close(const Router& router) {
  const bool closed = Ask(router, "DeletePortMapping", PortArguments(opened_)).status == 200;
  REXSYS_INFO("[online] the router's port is {}", closed ? "closed" : "still open: the router did not answer");
}

}  // namespace gtav::online
