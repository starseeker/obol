#ifndef OBOL_SBSTRING_H
#define OBOL_SBSTRING_H

/**************************************************************************\
 * Copyright (c) Kongsberg Oil & Gas Technologies AS
 * All rights reserved.
 * 
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 * 
 * Redistributions of source code must retain the above copyright notice,
 * this list of conditions and the following disclaimer.
 * 
 * Redistributions in binary form must reproduce the above copyright
 * notice, this list of conditions and the following disclaimer in the
 * documentation and/or other materials provided with the distribution.
 * 
 * Neither the name of the copyright holder nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 * 
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
\**************************************************************************/

#include <cstdarg>
#include <cstdio>
#include <cstdint>
#include <string>
#include <string_view>
#include <cstring>

#ifdef OBOL_INTERNAL
 #define OBOL_ALLOW_SBINTLIST
 #include <Inventor/lists/SbIntList.h>
 #undef OBOL_ALLOW_SBINTLIST
#else
 #include <Inventor/lists/SbIntList.h>
#endif // OBOL_INTERNAL

// *************************************************************************

/*!
  \class SbString SbString.h Inventor/SbString.h
  \brief A string class with utilities for search and format operations.

  \ingroup coin_base

  SbString wraps a `std::string` and provides the Open Inventor API for
  string manipulation: construction from `char *` and `wchar_t *`,
  substring search, case-sensitive and case-insensitive comparison, hash
  computation, and `sprintf`-style formatting.

  \sa SbName
*/
class OBOL_DLL_API SbString {
public:
  SbString(void) noexcept;
  SbString(const char * s);
  SbString(const wchar_t * s);
  SbString(const char * s, int start, int end);
  SbString(const SbString & s);
  SbString(SbString && s) noexcept;
  SbString(const int digits);
  ~SbString();

  uint32_t hash(void) const {
    return static_cast<uint32_t>(std::hash<std::string_view>{}(this->view()));
  }

  static uint32_t hash(const char * s) {
    return static_cast<uint32_t>(std::hash<std::string_view>{}(s ? s : ""));
  }

  int getLength(void) const {
    return static_cast<int>(this->view().length());
  }

  void makeEmpty(SbBool freeold = TRUE) {
    if (freeold) {
      delete this->str_;
      this->str_ = nullptr;
    } else if (this->str_) {
      this->str_->clear();
    }
    this->sso_len_ = 0;
    this->sso_[0] = '\0';
  }

  const char * getString(void) const {
    return this->str_ ? this->str_->c_str() : this->sso_;
  }

  SbString getSubString(int startidx, int endidx = -1) const {
    if (startidx < 0) return SbString();

    const std::string_view sv = this->view();
    if (endidx == -1) endidx = static_cast<int>(sv.length()) - 1;

    if (startidx < static_cast<int>(sv.length()) && endidx >= startidx) {
      return SbString(sv.data(), startidx, endidx);
    }
    return SbString();
  }

  void deleteSubString(int startidx, int endidx = -1) {
    if (startidx < 0) return;

    const int len = this->getLength();
    if (endidx == -1) endidx = len - 1;

    if (startidx < len && endidx >= startidx) {
      const size_t count = static_cast<size_t>(endidx - startidx + 1);
      if (this->str_) {
        this->str_->erase(static_cast<size_t>(startidx), count);
      } else {
        const size_t tail = static_cast<size_t>(len) - static_cast<size_t>(endidx) - 1;
        std::memmove(this->sso_ + startidx, this->sso_ + endidx + 1, tail + 1);
        this->sso_len_ = static_cast<uint8_t>(static_cast<size_t>(len) - count);
      }
    }
  }

  void addIntString(const int value) {
    char buf[32];
    const int n = std::snprintf(buf, sizeof(buf), "%d", value);
    if (n > 0) this->appendData(buf, static_cast<size_t>(n));
  }

  char operator[](int index) const {
    const std::string_view sv = this->view();
    return (index >= 0 && index < static_cast<int>(sv.length())) ? sv[static_cast<size_t>(index)] : '\0';
  }

  SbString & operator=(const char * s) {
    if (!s || s[0] == '\0') {
      this->makeEmpty(FALSE);
    } else {
      this->assignData(s, std::strlen(s));
    }
    return *this;
  }

  SbString & operator=(const SbString & s);
  SbString & operator=(SbString && s) noexcept;

  SbString & operator+=(const char * s) {
    if (s && s[0] != '\0') this->appendData(s, std::strlen(s));
    return *this;
  }

  SbString & operator+=(const SbString & s) {
    const std::string_view sv = s.view();
    if (!sv.empty()) this->appendData(sv.data(), sv.length());
    return *this;
  }

  SbString & operator+=(const char c) {
    this->appendData(&c, 1);
    return *this;
  }

  int operator!(void) const { return this->view().empty(); }

  int compareSubString(const char * text, int offset = 0) const {
    const std::string_view sv = this->view();
    if (!text || offset < 0 || offset >= static_cast<int>(sv.length())) {
      return text && *text ? -1 : 0;
    }

    return sv.substr(static_cast<size_t>(offset), std::strlen(text)).compare(text);
  }

  SbString & sprintf(const char * formatstr, ...) OBOL_PRINTF_FORMAT(2, 3) {
    va_list args;
    va_start(args, formatstr);
    vsprintf(formatstr, args);
    va_end(args);
    return *this;
  }

  SbString & vsprintf(const char * formatstr, va_list args) OBOL_PRINTF_FORMAT(2, 0) {
    va_list args_copy;
    va_copy(args_copy, args);
    int size = std::vsnprintf(nullptr, 0, formatstr, args_copy);
    va_end(args_copy);

    if (size > 0) {
      if (!this->str_ && static_cast<size_t>(size) < SSO_CAPACITY) {
        std::vsnprintf(this->sso_, SSO_CAPACITY, formatstr, args);
        this->sso_len_ = static_cast<uint8_t>(size);
      } else {
        std::string & target = this->mutableString();
        target.resize(static_cast<size_t>(size) + 1);
        std::vsnprintf(&target[0], static_cast<size_t>(size) + 1, formatstr, args);
        target.resize(static_cast<size_t>(size));
      }
    } else {
      this->makeEmpty(FALSE);
    }

    return *this;
  }

  void apply(char (*func)(char input)) {
    if (this->str_) {
      for (char & c : *this->str_) c = func(c);
    } else {
      for (uint8_t i = 0; i < this->sso_len_; ++i) this->sso_[i] = func(this->sso_[i]);
    }
  }

  int find(const SbString & s) const;
  SbBool findAll(const SbString & s, SbIntList & found) const;

  SbString lower() const;
  SbString upper() const;

  void print(std::FILE * fp) const;

  friend int operator==(const SbString & sbstr, const char * s);
  friend int operator==(const char * s, const SbString & sbstr);
  friend int operator==(const SbString & str1, const SbString & str2);
  friend int operator!=(const SbString & sbstr, const char * s);
  friend int operator!=(const char * s, const SbString & sbstr);
  friend int operator!=(const SbString & str1, const SbString & str2);
  friend int operator<(const SbString & sbstr, const char * s);
  friend int operator<(const char * s, const SbString & sbstr);
  friend int operator<(const SbString & str1, const SbString & str2);
  friend int operator>(const SbString & sbstr, const char * s);
  friend int operator>(const char * s, const SbString & sbstr);
  friend int operator>(const SbString & str1, const SbString & str2);
  friend const SbString operator+(const SbString & str1, const SbString & str2);
  friend const SbString operator+(const SbString & sbstr, const char * s);
  friend const SbString operator+(const char * s, const SbString & sbstr);

private:
  static constexpr size_t SSO_CAPACITY = 24;

  std::string_view view(void) const noexcept {
    return this->str_ ? std::string_view(*this->str_) : std::string_view(this->sso_, this->sso_len_);
  }
  void assignData(const char * data, size_t len);
  void appendData(const char * data, size_t len);
  std::string & mutableString(void);

  std::string * str_;
  char sso_[SSO_CAPACITY];
  uint8_t sso_len_;
};

inline int operator==(const SbString & sbstr, const char * s)
{ return (sbstr.view().compare(s ? s : "") == 0); }
inline int operator==(const char * s, const SbString & sbstr)
{ return (sbstr.view().compare(s ? s : "") == 0); }
inline int operator==(const SbString & str1, const SbString & str2)
{ return (str1.view() == str2.view()); }

inline int operator!=(const SbString & sbstr, const char * s)
{ return (sbstr.view().compare(s ? s : "") != 0); }
inline int operator!=(const char * s, const SbString & sbstr)
{ return (sbstr.view().compare(s ? s : "") != 0); }
inline int operator!=(const SbString & str1, const SbString & str2)
{ return (str1.view() != str2.view()); }

inline int operator<(const SbString & sbstr, const char * s)
{ return (sbstr.view().compare(s ? s : "") < 0); }
inline int operator<(const char * s, const SbString & sbstr)
{ return (std::string_view(s ? s : "") < sbstr.view()); }
inline int operator<(const SbString & str1, const SbString & str2)
{ return (str1.view() < str2.view()); }

inline int operator>(const SbString & sbstr, const char * s)
{ return (sbstr.view().compare(s ? s : "") > 0); }
inline int operator>(const char * s, const SbString & sbstr)
{ return (std::string_view(s ? s : "") > sbstr.view()); }
inline int operator>(const SbString & str1, const SbString & str2)
{ return (str1.view() > str2.view()); }

inline const SbString operator+(const SbString & str1, const SbString & str2)
{ 
  SbString newstr(str1);
  newstr += str2;
  return newstr;
}
inline const SbString operator+(const SbString & sbstr, const char * s)
{
  SbString newstr(sbstr);
  newstr += s;
  return newstr;
}
inline const SbString operator+(const char * s, const SbString & sbstr)
{
  SbString newstr(s);
  newstr += sbstr;
  return newstr;
}

#endif // !OBOL_SBSTRING_H
