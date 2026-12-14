// DLL of a pretend mod for test_host.cpp.
#include <stdexcept>
#include <string>

extern "C" __declspec(dllexport) const char* echo(const char* text) {
  static std::string answer;
  answer = text;
  return answer.c_str();
}
extern "C" __declspec(dllexport) const char* nothing(const char*) { return nullptr; }
extern "C" __declspec(dllexport) const char* fails(const char*) { throw std::runtime_error("on purpose"); }
