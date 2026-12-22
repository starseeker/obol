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

/*!
  \class SbString SbString.h Inventor/SbString.h
  \brief The SbString class is a string class with convenience functions for string operations.

  \ingroup coin_base

  This is the class used for storing and working with character
  strings. It automatically takes care of supporting all the
  "bookkeeping" tasks usually associated with working with character
  strings, like memory allocation and deallocation etc.

  This class should also be well suited for use by the application
  programmer throughout the application using the Coin library.

  This class has been modernized to use C++17 std::string and UTF-8 capabilities
  from the neacsum/utf8 library instead of custom string management.

  \sa SbName
*/

#include <Inventor/SbString.h>
#include "misc/SbHash.h"
#include <cctype>
#include <algorithm>
#include <locale>

#include <Inventor/lists/SbList.h>
#include "config.h"

SbString::SbString(void) noexcept : str_(nullptr), sso_len_(0)
{
  this->sso_[0] = '\0';
}

SbString::SbString(const char * str) : str_(nullptr), sso_len_(0)
{
  this->sso_[0] = '\0';
  if (str && str[0] != '\0') {
    this->assignData(str, std::strlen(str));
  }
}

SbString::SbString(const wchar_t * str) : str_(nullptr), sso_len_(0)
{
  this->sso_[0] = '\0';
  if (!str || str[0] == L'\0') return;

  const size_t wlen = std::wcslen(str);
  if (wlen < SSO_CAPACITY) {
    for (size_t i = 0; i < wlen; ++i) {
      this->sso_[i] = str[i] <= 0xFF ? static_cast<char>(str[i]) : '?';
    }
    this->sso_[wlen] = '\0';
    this->sso_len_ = static_cast<uint8_t>(wlen);
  } else {
    std::string & target = this->mutableString();
    target.reserve(wlen);
    for (size_t i = 0; i < wlen; ++i) {
      target += str[i] <= 0xFF ? static_cast<char>(str[i]) : '?';
    }
  }
}

SbString::SbString(const char * str, int start, int end) : str_(nullptr), sso_len_(0)
{
  this->sso_[0] = '\0';
  if (!str || start < 0) return;

  const size_t len = std::strlen(str);
  if (end == -1) end = static_cast<int>(len) - 1;
  if (end >= start && start < static_cast<int>(len)) {
    this->assignData(str + start, static_cast<size_t>(end - start + 1));
  }
}

SbString::SbString(const SbString & str) : str_(nullptr), sso_len_(0)
{
  this->sso_[0] = '\0';
  const std::string_view sv = str.view();
  if (!sv.empty()) {
    this->assignData(sv.data(), sv.length());
  }
}

SbString::SbString(SbString && str) noexcept : str_(str.str_), sso_len_(str.sso_len_)
{
  if (!this->str_) {
    std::memcpy(this->sso_, str.sso_, static_cast<size_t>(this->sso_len_) + 1);
  } else {
    this->sso_[0] = '\0';
  }
  str.str_ = nullptr;
  str.sso_len_ = 0;
  str.sso_[0] = '\0';
}

SbString::SbString(const int digits) : str_(nullptr), sso_len_(0)
{
  char buf[32];
  const int n = std::snprintf(buf, sizeof(buf), "%d", digits);
  this->sso_[0] = '\0';
  if (n > 0) {
    this->assignData(buf, static_cast<size_t>(n));
  }
}

SbString::~SbString()
{
  delete this->str_;
}

SbString &
SbString::operator=(const SbString & str)
{
  if (this != &str) {
    const std::string_view sv = str.view();
    if (sv.empty()) {
      this->makeEmpty(FALSE);
    } else {
      this->assignData(sv.data(), sv.length());
    }
  }
  return *this;
}

SbString &
SbString::operator=(SbString && str) noexcept
{
  if (this != &str) {
    delete this->str_;
    this->str_ = str.str_;
    this->sso_len_ = str.sso_len_;
    if (!this->str_) {
      std::memcpy(this->sso_, str.sso_, static_cast<size_t>(this->sso_len_) + 1);
    } else {
      this->sso_[0] = '\0';
    }
    str.str_ = nullptr;
    str.sso_len_ = 0;
    str.sso_[0] = '\0';
  }
  return *this;
}

void
SbString::assignData(const char * data, size_t len)
{
  if (this->str_) {
    this->str_->assign(data, len);
  } else if (len < SSO_CAPACITY) {
    std::memcpy(this->sso_, data, len);
    this->sso_[len] = '\0';
    this->sso_len_ = static_cast<uint8_t>(len);
  } else {
    this->str_ = new std::string(data, len);
    this->sso_len_ = 0;
    this->sso_[0] = '\0';
  }
}

void
SbString::appendData(const char * data, size_t len)
{
  if (len == 0) return;
  if (this->str_) {
    this->str_->append(data, len);
  } else if (static_cast<size_t>(this->sso_len_) + len < SSO_CAPACITY) {
    std::memcpy(this->sso_ + this->sso_len_, data, len);
    this->sso_len_ = static_cast<uint8_t>(this->sso_len_ + len);
    this->sso_[this->sso_len_] = '\0';
  } else {
    std::string * s = new std::string;
    s->reserve(static_cast<size_t>(this->sso_len_) + len);
    s->append(this->sso_, this->sso_len_);
    s->append(data, len);
    this->str_ = s;
    this->sso_len_ = 0;
    this->sso_[0] = '\0';
  }
}

std::string &
SbString::mutableString(void)
{
  if (!this->str_) {
    this->str_ = new std::string(this->sso_, this->sso_len_);
    this->sso_len_ = 0;
    this->sso_[0] = '\0';
  }
  return *this->str_;
}

// Helper function for find() and findAll().
static void
compute_prefix_function(SbList <int> & pi, const SbString & str)
{
  int len = str.getLength();
  pi.append(0);
  int k = 0;

  for (int q = 1; q < len; q++){
    while(k > 0 && (str.operator[](k) != str.operator[](q)))
      k = pi[k];
    if (str.operator[](k) == str.operator[](q))
      k++;
    pi.append(k);
  }
}

/*
   This is a reimplementation of sdbm hash algorithm from the sdbm project
*/
static unsigned int hash(const unsigned char * str, int n)
{
  unsigned long hash = 0;

  while (n--) {
    hash = (*str++) + (hash << 6) + (hash << 16) - hash;
  }

  return hash;
}

unsigned int SbHashFunc(const SbString & key) {
  const unsigned char * cKey = reinterpret_cast<const unsigned char *>(key.getString());
  return hash(cKey,key.getLength());
}


/*!
  If \a s is found, the method returns the first index where \a s
  starts. Otherwise it returns -1.

  Note: SbString::find() is a Coin specific extension to the original
  Open Inventor API.

  \sa SbString::findAll()
  \since Coin 2.0
*/
int
SbString::find(const SbString & strarg) const
{
  int lenthis = this->getLength();
  int lenstr = strarg.getLength();

  if (!lenthis) return -1;
  if (lenstr > lenthis) return -1;

  SbList<int> pi;
  compute_prefix_function(pi, strarg);
  int q = 0;

  for (int i = 0; i < lenthis; i ++){
    while (q > 0 && (strarg.operator[](q) != this->operator[](i)))
      q = pi.operator[](q - 1);
    if (strarg.operator[](q) == this->operator[](i))
      q++;
    if (q == lenstr){
      return (i - (lenstr - 1));
    }
  }
  return -1;
}

/*!
  All occurrences of \a str is represented in \a found as indices to
  the characters where \a str starts. If 1 or more is found, \c TRUE
  is returned, else \c FALSE is returned.

  Note: SbString::findAll() is an extension to the original Open
  Inventor API.

  \sa SbString::find()
  \since Coin 2.0
*/

SbBool
SbString::findAll(const SbString & strarg, SbIntList & found) const
{
  // The KMP string matching algorithm is used for this method
  int lenthis = this->getLength();
  int lenstr = strarg.getLength();
  found.truncate(0);

  if (!lenthis) return FALSE;
  if (lenstr > lenthis) return FALSE;

  SbList<int> pi;
  compute_prefix_function(pi, strarg);
  int q = 0;

  for (int i = 0; i < lenthis; i ++){
    while (q > 0 && (strarg.operator[](q) != this->operator[](i)))
      q = pi.operator[](q - 1);
    if (strarg.operator[](q) == this->operator[](i))
      q++;
    if (q == lenstr){
      found.append(i - (lenstr - 1));
      q = pi.operator[](q - 1);
    }
  }
  if (!found.getLength()) return FALSE;
  return TRUE;
}

/*!
  Converts all of the characters to lowercase using UTF-8 aware conversion.

  \since Coin 3.1
*/
SbString
SbString::lower() const
{
  SbString newstr(*this);
  newstr.apply([](char c) {
    return static_cast<char>(::tolower(static_cast<unsigned char>(c)));
  });
  return newstr;
}

/*!
  Converts all of the characters to uppercase using UTF-8 aware conversion.

  \since Coin 3.1
*/
SbString
SbString::upper() const
{
  SbString newstr(*this);
  newstr.apply([](char c) {
    return static_cast<char>(::toupper(static_cast<unsigned char>(c)));
  });
  return newstr;
}

/*!
  Dump the state of this object to the \a fp file stream. Only works in
  debug version of library, method does nothing in an optimized build.
*/
void
SbString::print([[maybe_unused]] std::FILE * fp) const
{
#if OBOL_DEBUG
  std::fputs(this->getString(),fp);
#endif // OBOL_DEBUG
}


/*!
  \fn SbString::SbString(void)
  This is the default constructor.  It initializes the string to be empty.
*/

/*!
  \fn SbString::SbString(const SbString & str)
  This is the copy constructor.
*/

/*!
  \fn SbString::SbString(const char * str)
  This constructor assigns from the given string.
*/

/*!
  \fn SbString::SbString(const wchar_t * str)
  This constructor converts the given string to UTF-8 and assigns it.
*/

/*!
  \fn SbString::SbString(const char * str, int start, int end)

  This constructor constructs a string from the given substring from
  \a start to \a end indices inclusive. If \a end is -1, the substring
  from \a start until the end of the string is used.
*/


/*!
  \fn SbString::SbString(const int digits)

  Construct an SbString instance containing the \a digits of the
  integer argument.
 */

/*!
  \fn void SbString::addIntString(const int value)

  Constructs a string from the given integer (e.g. intToString(42)
  creates the string "42"), and adds this to the contents of the
  string.
*/

/*!
  \fn int SbString::compareSubString(const char * text, int offset = 0) const

  Uses \a text as a substring to be compared to the string, starting at
  offset \a offset.  Return value is 0 upon success, and the failing
  character comparison difference upon failure.
*/

/*!
  \fn SbString SbString::getSubString(int startidx, int endidx) const

  This method returns a new string which contains a substring defined
  by the given indices \a startidx and \a endidx (inclusive).

  If \a endidx is -1, the substring from \a startidx to the end of the
  string is used.

  This will return a string which is (\a endidx - \a startidx + 1)
  characters long, i.e. if this string is "foo/bar" and we call by
  SbString::getSubString(0, 3), the returned string will be "foo/".
*/

/*!
  \fn void SbString::deleteSubString(int startidx, int endidx)

  This method deletes the substring defined by \a startidx and \a endidx
  (inclusive).  If \a endidx is -1, the substring from \a startidx to the
  end of the string is deleted.
*/

/*!
  \fn SbString::~SbString()

  The destructor. Deallocates any internal resources used during the
  lifetime of the SbString instance.
*/

/*!
  \fn uint32_t SbString::hash(void) const

  This method returns a reasonable hash value for the current string.

  \sa uint32_t SbString::hash(const char * s)
*/

/*!
  \fn uint32_t SbString::hash(const char * s)

  This static method returns a hash value for the given string.
*/

/*!
  \fn int SbString::getLength(void) const

  This method returns the length of the string.
*/

/*!
  \fn const char * SbString::getString(void) const

  This method returns the pointer to the string (character array).
*/

/*!
  \fn void SbString::makeEmpty(SbBool freeold)

  This method clears the string, making it an empty string ("").
  If \a freeold is \c TRUE (which is the default), the memory used by
  the old string is freed.  Otherwise, memory will be kept and reused
  when the string is manipulated later.
*/

/*!
  \fn char SbString::operator[](int index) const

  Returns character at position \a index in the string.

  \sa getSubString()
*/

/*!
  \fn SbString & SbString::operator=(const char * str)

  This is the assignment operator.
*/

/*!
  \fn SbString & SbString::operator=(const SbString & str)

  Assign from the given string.
*/

/*!
  \fn SbString & SbString::operator+=(const char * str)

  Concatenate the given string to the end of the current one.
*/

/*!
  \fn SbString & SbString::operator+=(const SbString & str)

  Concatenate the given string to the end of the current one.
*/

/*!
  \fn SbString & SbString::operator+=(const char c)

  Concatenate the given character to the end of the current string.

  \note This member function is not compatible with OpenInventor.
*/

/*!
  \fn int SbString::operator!(void) const

  This unary operator results in \c TRUE if the current string is empty ("")
  or \c FALSE otherwise.
*/

/*!
  \fn int operator==(const SbString & str, const char * s)

  Equality operator. Check if the strings have the same contents.

  \relates SbString
*/

/*!
  \fn int operator==(const char * s, const SbString & str)

  Equality operator. Check if the strings have the same contents.

  \relates SbString
*/

/*!
  \fn int operator==(const SbString & str1, const SbString & str2)

  Equality operator. Check if the strings have the same contents.

  \relates SbString
*/

/*!
  \fn int operator!=(const SbString & str, const char * s)

  Inequality operator.

  \relates SbString
*/

/*!
  \fn int operator!=(const char * s, const SbString & str)

  Inequality operator.

  \relates SbString
*/

/*!
  \fn int operator!=(const SbString & str1, const SbString & str2)

  Inequality operator.

  \relates SbString
*/

/*!
  \fn int operator<(const SbString & str, const char * s)

  Less than operator. Results in \c TRUE if the first character that
  does not match has a lower value in \a str than in \a s.

  \relates SbString
*/

/*!
  \fn int operator<(const char * s, const SbString & str)

  Less than operator. Results in \c TRUE if the first character that
  does not match has a lower value in \a s than in \a str.

  \relates SbString
*/

/*!
  \fn int operator<(const SbString & str1, const SbString & str2)

  Less than operator. Results in \c TRUE if the first character that
  does not match has a lower value in \a str1 than in \a str2.

  \relates SbString
*/

/*!
  \fn int operator>(const SbString & str, const char * s)

  Greater than operator. Results in \c TRUE if the first character that
  does not match has a higher value in \a str than in \a s.

  \relates SbString
*/

/*!
  \fn int operator>(const char * s, const SbString & str)

  Greater than operator. Results in \c TRUE if the first character that
  does not match has a higher value in \a s than in \a str.

  \relates SbString
*/

/*!
  \fn int operator>(const SbString & str1, const SbString & str2)

  Greater than operator. Results in \c TRUE if the first character that
  does not match has a higher value in \a str1 than in \a str2.

  \relates SbString
*/

/*!
  \fn const SbString operator+(const SbString & str1, const SbString & str2)

  Addition operator.

  \relates SbString
*/

/*!
  \fn const SbString operator+(const SbString & sbstr, const char * s)

  Addition operator.

  \relates SbString
*/

/*!
  \fn const SbString operator+(const char * s, const SbString & sbstr)

  Addition operator.

  \relates SbString
*/

/*!
  \fn SbString & SbString::sprintf(const char * formatstr, ...)

  Set SbString instance to the formatted string \a formatstr,
  replacing the current contents.  The control characters within \a
  formatstr and the remaining arguments should follow the conventions
  of the printf() call.

  Note that this function is not part of the original Open Inventor
  API.
*/

/*!
  \fn SbString & SbString::vsprintf(const char * formatstr, va_list args)

  Set SbString instance to the formatted string \a formatstr,
  replacing the current contents.  The control characters within \a
  formatstr and the arguments of the \a args argument list should
  follow the conventions of the printf() call.

  Note that this function is not part of the original Open Inventor
  API.
*/

/*!
  \fn void SbString::apply(char (*func)(char input))

  Apply the conversion function \a func to every character of the
  current string.  \a func is a pointer to a function that takes a
  character as input and returns a (probably converted) character.

  Note that this function is not part of the original Open Inventor
  API.
*/

