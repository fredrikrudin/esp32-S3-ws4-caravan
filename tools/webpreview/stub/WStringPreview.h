#pragma once
/* A String for the PC preview: Arduino's API, kept in a std::string */
#include <string>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <ctype.h>
class __FlashStringHelper;
#define FPSTR(p) (reinterpret_cast<const __FlashStringHelper *>(p))
#define F(s) FPSTR(s)
#define PROGMEM
#define PGM_P const char *
#define strlen_P strlen
class String {
  std::string s_;
 public:
  String(const char *s = "") : s_(s ? s : "") {}
  String(const std::string &s) : s_(s) {}
  String(const __FlashStringHelper *s) : s_((const char *)s) {}
  String(char c) : s_(1, c) {}
  String(int v) : s_(std::to_string(v)) {}
  String(unsigned v) : s_(std::to_string(v)) {}
  String(long v) : s_(std::to_string(v)) {}
  String(unsigned long v) : s_(std::to_string(v)) {}
  String(float v, int d = 2) { char b[32]; snprintf(b, sizeof b, "%.*f", d, v); s_ = b; }
  String(double v, int d = 2) { char b[32]; snprintf(b, sizeof b, "%.*f", d, v); s_ = b; }
  const char *c_str() const { return s_.c_str(); }
  unsigned length() const { return s_.size(); }
  bool isEmpty() const { return s_.empty(); }
  void reserve(unsigned n) { s_.reserve(n); }
  bool concat(const char *p, unsigned n) { s_.append(p, n); return true; }
  String substring(unsigned a, unsigned b) const { if (a > s_.size()) a = s_.size(); if (b > s_.size()) b = s_.size(); return b <= a ? String() : String(s_.substr(a, b - a)); }
  String substring(unsigned a) const { return a >= s_.size() ? String() : String(s_.substr(a)); }
  int indexOf(char c, unsigned from = 0) const { auto i = s_.find(c, from); return i == std::string::npos ? -1 : (int)i; }
  int indexOf(const char *t, unsigned from = 0) const { auto i = s_.find(t, from); return i == std::string::npos ? -1 : (int)i; }
  int indexOf(const String &t, unsigned from = 0) const { return indexOf(t.c_str(), from); }
  int lastIndexOf(char c) const { auto i = s_.rfind(c); return i == std::string::npos ? -1 : (int)i; }
  bool startsWith(const char *t) const { return s_.compare(0, strlen(t), t) == 0; }
  bool startsWith(const String &t) const { return startsWith(t.c_str()); }
  bool endsWith(const char *t) const { size_t n = strlen(t); return s_.size() >= n && s_.compare(s_.size() - n, n, t) == 0; }
  bool operator==(const char *t) const { return s_ == t; }
  bool operator!=(const char *t) const { return s_ != t; }
  bool operator==(const String &t) const { return s_ == t.s_; }
  bool operator!=(const String &t) const { return s_ != t.s_; }
  String operator+(const String &t) const { return String(s_ + t.s_); }
  String operator+(const char *t) const { return String(s_ + t); }
  String &operator+=(const String &t) { s_ += t.s_; return *this; }
  String &operator+=(const char *t) { s_ += t; return *this; }
  String &operator+=(const __FlashStringHelper *t) { s_ += (const char *)t; return *this; }
  String &operator+=(char c) { s_ += c; return *this; }
  char operator[](unsigned i) const { return i < s_.size() ? s_[i] : 0; }
  int toInt() const { return atoi(s_.c_str()); }
  float toFloat() const { return atof(s_.c_str()); }
  void trim() { size_t a = s_.find_first_not_of(" \t\r\n"); if (a == std::string::npos) { s_.clear(); return; } size_t b = s_.find_last_not_of(" \t\r\n"); s_ = s_.substr(a, b - a + 1); }
  void toLowerCase() { for (auto &c : s_) c = tolower((unsigned char)c); }
};
inline String operator+(const char *a, const String &b) { return String(a) + b; }
