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
    std::hash<std::string> hasher;
    return static_cast<uint32_t>(hasher(this->string()));
  }
  
  static uint32_t hash(const char * s) { 
    std::hash<std::string> hasher;
    return static_cast<uint32_t>(hasher(s ? s : ""));
  }

  int getLength(void) const { 
    return static_cast<int>(this->string().length());
  }

  void makeEmpty(SbBool freeold = TRUE) {
    if (freeold) {
      delete this->str_;
      this->str_ = nullptr;
    } else if (this->str_) {
      this->str_->clear();
    }
  }

  const char * getString(void) const { return this->string().c_str(); }

  SbString getSubString(int startidx, int endidx = -1) const {
    if (startidx < 0) return SbString();
    
    std::string temp = this->string();
    if (endidx == -1) endidx = static_cast<int>(temp.length()) - 1;
    
    if (startidx < static_cast<int>(temp.length()) && endidx >= startidx) {
      return SbString(temp.substr(startidx, endidx - startidx + 1).c_str());
    }
    return SbString();
  }
  
  void deleteSubString(int startidx, int endidx = -1) {
    if (startidx < 0) return;
    
    if (endidx == -1) endidx = static_cast<int>(this->string().length()) - 1;
    
    if (startidx < static_cast<int>(this->string().length()) && endidx >= startidx) {
      this->mutableString().erase(startidx, endidx - startidx + 1);
    }
  }

  void addIntString(const int value) { this->mutableString() += std::to_string(value); }

  char operator[](int index) const { 
    return (index >= 0 && index < static_cast<int>(this->string().length())) ? this->string()[index] : '\0';
  }

  SbString & operator=(const char * s) {
    if (!s || s[0] == '\0') {
      this->makeEmpty(FALSE);
    } else {
      this->mutableString() = s;
    }
    return *this;
  }
  
  SbString & operator=(const SbString & s);
  SbString & operator=(SbString && s) noexcept;

  SbString & operator+=(const char * s) {
    if (s) this->mutableString() += s;
    return *this;
  }
  
  SbString & operator+=(const SbString & s) {
    this->mutableString() += s.string();
    return *this;
  }
  
  SbString & operator+=(const char c) {
    this->mutableString() += c;
    return *this;
  }

  int operator!(void) const { return this->string().empty(); }

  int compareSubString(const char * text, int offset = 0) const {
    if (!text || offset < 0 || offset >= static_cast<int>(this->string().length())) {
      return text && *text ? -1 : 0;
    }
    
    std::string substr = this->string().substr(offset, std::strlen(text));
    return substr.compare(text);
  }

  SbString & sprintf(const char * formatstr, ...) OBOL_PRINTF_FORMAT(2, 3) {
    va_list args;
    va_start(args, formatstr);
    vsprintf(formatstr, args);
    va_end(args);
    return *this;
  }
  
  SbString & vsprintf(const char * formatstr, va_list args) OBOL_PRINTF_FORMAT(2, 0) {
    // Probe the required size using a copy of the va_list, so the
    // original remains valid for the actual formatting call.
    va_list args_copy;
    va_copy(args_copy, args);
    int size = std::vsnprintf(nullptr, 0, formatstr, args_copy);
    va_end(args_copy);

    if (size > 0) {
      std::string & target = this->mutableString();
      target.resize(size + 1);
      std::vsnprintf(&target[0], size + 1, formatstr, args);
      target.resize(size); // Remove the null terminator
    } else {
      this->mutableString().clear();
    }

    return *this;
  }

  void apply(char (*func)(char input)) {
    std::string & target = this->mutableString();
    std::transform(target.begin(), target.end(), target.begin(), func);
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
  const std::string & string(void) const noexcept;
  std::string & mutableString(void);
  std::string * str_;
};

inline int operator==(const SbString & sbstr, const char * s)
{ return (sbstr.string().compare(s ? s : "") == 0); }
inline int operator==(const char * s, const SbString & sbstr)
{ return (sbstr.string().compare(s ? s : "") == 0); }
inline int operator==(const SbString & str1, const SbString & str2)
{ return (str1.string() == str2.string()); }

inline int operator!=(const SbString & sbstr, const char * s)
{ return (sbstr.string().compare(s ? s : "") != 0); }
inline int operator!=(const char * s, const SbString & sbstr)
{ return (sbstr.string().compare(s ? s : "") != 0); }
inline int operator!=(const SbString & str1, const SbString & str2)
{ return (str1.string() != str2.string()); }

inline int operator<(const SbString & sbstr, const char * s)
{ return (sbstr.string().compare(s ? s : "") < 0); }
inline int operator<(const char * s, const SbString & sbstr)
{ return ((s ? s : "") < sbstr.string()); }
inline int operator<(const SbString & str1, const SbString & str2)
{ return (str1.string() < str2.string()); }

inline int operator>(const SbString & sbstr, const char * s)
{ return (sbstr.string().compare(s ? s : "") > 0); }
inline int operator>(const char * s, const SbString & sbstr)
{ return ((s ? s : "") > sbstr.string()); }
inline int operator>(const SbString & str1, const SbString & str2)
{ return (str1.string() > str2.string()); }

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
