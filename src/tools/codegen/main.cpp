/*
SoLoud audio engine
Copyright (c) 2013-2020 Jari Komppa

This software is provided 'as-is', without any express or implied
warranty. In no event will the authors be held liable for any damages
arising from the use of this software.

Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it
freely, subject to the following restrictions:

   1. The origin of this software must not be misrepresented; you must not
   claim that you wrote the original software. If you use this software
   in a product, an acknowledgment in the product documentation would be
   appreciated but is not required.

   2. Altered source versions must be plainly marked as such, and must not be
   misrepresented as being the original software.

   3. This notice may not be removed or altered from any source
   distribution.
*/

// Generates the "C" api (include/soloud_c.h and src/c_api/soloud_c.cpp) and the C# bindings to it (src/c_api/soloud.cs)
// from the c++ headers.
//
// What ends up in the api is decided by the layout of the headers: in a class, only what is in the first "public:" section is exposed, and
// every further "public:" label toggles that, so internal things that have to be public go behind a second one. Methods named *_internal are
// never exposed. Free functions are exposed from the namespaces in isApiNamespace. Methods that take something which can't be created through
// the "C" api (see isOpaque) are left out.
//
// The comment right above a declaration, or behind it on the same line, becomes its documentation.

#include <algorithm>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <utility>
#include <vector>

#define VERSION "SoLoud C-Api Code Generator (c)2013-2020 Jari Komppa http://iki.fi/sol/"

using std::string;
using std::vector;

static const char *const gIncludeFile[] = {
    "soloud.h",
    "soloud_audiosource.h",
    "soloud_ay.h",
    "soloud_bassboostfilter.h",
    "soloud_biquadresonantfilter.h",
    "soloud_bus.h",
    "soloud_config.h",
    "soloud_dcremovalfilter.h",
    "soloud_duckfilter.h",
    "soloud_echofilter.h",
    "soloud_eqfilter.h",
    "soloud_error.h",
    "soloud_fader.h",
    "soloud_fftfilter.h",
    "soloud_filter.h",
    "soloud_flangerfilter.h",
    "soloud_freeverbfilter.h",
    "soloud_ll_mixing.h",
    "soloud_lofifilter.h",
    "soloud_loudness.h",
    "soloud_monotone.h",
    "soloud_noise.h",
    "soloud_openmpt.h",
    "soloud_queue.h",
    "soloud_robotizefilter.h",
    "soloud_sfxr.h",
    "soloud_speech.h",
    "soloud_tedsid.h",
    "soloud_vic.h",
    "soloud_vizsn.h",
    "soloud_wav.h",
    "soloud_waveshaperfilter.h",
    "soloud_wavstream.h",
};

struct Token
{
	string mText;
	int mLine;
	string mComment; // in the lines right above it, or behind it on the same line
	string mTrailing;
};

typedef vector<Token> Tokens;

struct Param
{
	string mType; // as declared in the "C" api
	string mName;
	string mDefault;
	string mCast;  // what turns the "C" parameter back into the c++ one in a call
	string mFixed; // what is always passed to the c++ function, for a parameter which the "C" api doesn't have
};

struct Method
{
	string mName;
	string mRetType;
	string mCppRetType; // set if it is one that the "C" api returns as an int
	vector<Param> mParam;
	bool mHasDefaults;
	string mDoc;
};

struct Enum
{
	string mName;
	string mValue;
	string mDoc;
};

struct EnumType
{
	string mName; // empty for anonymous ones
	vector<Enum> mValue;
	bool mUsed; // by some function. Enums outside of classes are only included in the api if they are.
};

struct Class
{
	string mName;
	string mParent;
	string mFilename;
	vector<Tokens> mDecl; // exposed declarations, turned into methods once all the types are known
	vector<Method> mMethod;
	vector<EnumType> mEnum;
	bool mHasCtor;
	Method mCtor;
	string mDoc;
};

// Structs and function pointer types, which are only included in the api if some function uses them

struct Struct
{
	string mName;
	vector<Tokens> mField;
	bool mUsed;
};

struct Callback
{
	string mName;
	Tokens mDecl;
	bool mUsed;
};

static vector<Class> gClass;
static vector<Class> gNamespace; // free functions, as the methods of the namespace they are in
static vector<EnumType> gNamespaceEnum;
static vector<Struct> gStruct;
static vector<Callback> gCallback;

// State of the file being parsed
static string gFilename;
static Tokens gToken;
static size_t gPos;

[[noreturn]] static void parseError(const string &aMessage, int aLine)
{
	fprintf(stderr, "%s:%d: %s\n", gFilename.c_str(), aLine, aMessage.c_str());
	exit(1);
}

static string loadFile(const string &aFilename)
{
	FILE *f = fopen(aFilename.c_str(), "rb");
	if (!f)
	{
		fprintf(stderr, "Can't open %s\n", aFilename.c_str());
		exit(1);
	}
	string data;
	char buf[4096];
	size_t count;
	while ((count = fread(buf, 1, sizeof(buf), f)) > 0)
		data.append(buf, count);
	fclose(f);
	return data;
}

static bool isIdentifier(char c)
{
	return isalnum((unsigned char)c) || c == '_';
}

// Strip the comment markers and the indentation
static string commentText(const string &aComment)
{
	const bool block = aComment.starts_with("/*");
	const string body = aComment.substr(2, aComment.size() - (block ? 4 : 2));
	string text;
	size_t start = 0;
	while (start < body.size())
	{
		const size_t end = std::min(body.find('\n', start), body.size());
		const size_t first = body.find_first_not_of(block ? "\t" : " ", start);
		const size_t last = body.find_last_not_of(" \t\r", end - (end > start));
		if (first != string::npos && last != string::npos && first <= last && last >= start && first < end)
			text += body.substr(first, last - first + 1);
		text += "\n";
		start = end + 1;
	}
	while (text.starts_with("\n"))
		text.erase(0, 1);
	while (text.ends_with("\n"))
		text.pop_back();
	return text;
}

// Split source into tokens, dropping preprocessor directives
static Tokens tokenize(const string &aSource)
{
	Tokens tokens;
	string comment; // to be attached to the next token
	int line = 1;
	bool lineStart = true;
	bool lineEmpty = true;
	size_t i = 0;
	while (i < aSource.size())
	{
		const char c = aSource[i];
		size_t end = i + 1;
		const bool isComment = aSource.compare(i, 2, "//") == 0 || aSource.compare(i, 2, "/*") == 0;
		if (c == '\n')
		{
			if (lineEmpty)
				comment.clear();
			line++;
			lineStart = true;
			lineEmpty = true;
		}
		else if (isspace((unsigned char)c))
		{
		}
		else if (aSource.compare(i, 2, "//") == 0)
		{
			end = aSource.find('\n', i);
		}
		else if (aSource.compare(i, 2, "/*") == 0)
		{
			end = aSource.find("*/", i + 2);
			if (end != string::npos)
				end += 2;
		}
		else if (c == '#' && lineStart)
		{
			end = aSource.find('\n', i);
			while (end != string::npos && (aSource[end - 1] == '\\' || aSource.compare(end - 2, 2, "\\\r") == 0))
				end = aSource.find('\n', end + 1);
		}
		else
		{
			lineStart = false;
			if (isIdentifier(c))
			{
				// numbers include the decimal point
				while (end < aSource.size() && (isIdentifier(aSource[end]) || (isdigit((unsigned char)c) && aSource[end] == '.')))
					end++;
			}
			else if (c == '"' || c == '\'')
			{
				while (end < aSource.size() && aSource[end] != c)
					end += aSource[end] == '\\' ? 2 : 1;
				end++;
			}
			else if (aSource.compare(i, 2, "::") == 0)
			{
				end++;
			}
			tokens.push_back({aSource.substr(i, end - i), line, comment, ""});
			comment.clear();
		}
		if (end > aSource.size())
			end = aSource.size();
		if (isComment)
		{
			const string text = commentText(aSource.substr(i, end - i));
			if (!tokens.empty() && tokens.back().mLine == line)
				tokens.back().mTrailing = text;
			else if (aSource[i + 1] == '*')
				comment = text; // a line comment above it is a heading
			else
				comment += (comment.empty() ? "" : "\n") + text;
		}
		if (!isspace((unsigned char)c))
			lineEmpty = false;
		if (c != '\n')
		{
			for (size_t j = i; j < end; j++)
				line += aSource[j] == '\n';
		}
		i = end;
	}
	return tokens;
}

static const Token &peek()
{
	if (gPos >= gToken.size())
		parseError("unexpected end of file", gToken.empty() ? 1 : gToken.back().mLine);
	return gToken[gPos];
}

static Token next()
{
	const Token &t = peek();
	gPos++;
	return t;
}

static bool accept(const char *aText)
{
	if (peek().mText != aText)
		return false;
	gPos++;
	return true;
}

static void expect(const char *aText)
{
	const Token t = next();
	if (t.mText != aText)
		parseError("expected \"" + string(aText) + "\", not \"" + t.mText + "\"", t.mLine);
}

// The documentation of a declaration that starts with aFirst and whose last token has just been read
static string documentation(const Token &aFirst)
{
	return aFirst.mComment.empty() ? gToken[gPos - 1].mTrailing : aFirst.mComment;
}

// Skip the rest of a {} block whose opening brace has been read
static void skipBlock()
{
	int depth = 1;
	while (depth > 0)
	{
		const string s = next().mText;
		if (s == "{")
			depth++;
		if (s == "}")
			depth--;
	}
}

// Read a declaration up to its end, which is either a semicolon or a function body. The body or a {} initializer is dropped.
static Tokens readDeclaration()
{
	Tokens decl;
	for (;;)
	{
		const Token t = next();
		if (t.mText == ";")
			return decl;
		if (t.mText == "{")
		{
			skipBlock();
			if (gPos < gToken.size())
				accept(";");
			return decl;
		}
		decl.push_back(t);
	}
}

// Skip a nested type and any member declared along with it
static void skipType()
{
	while (peek().mText != ";" && peek().mText != "{")
		next();
	if (accept("{"))
		skipBlock();
	while (!accept(";"))
		next();
}

static bool contains(const Tokens &aTokens, const char *aText)
{
	for (const Token &t : aTokens)
		if (t.mText == aText)
			return true;
	return false;
}

// Find a token which isn't nested in any kind of brackets. Returns the token count if there is none.
static size_t findTopLevel(const Tokens &aTokens, size_t aStart, const char *aText)
{
	int depth = 0;
	for (size_t i = aStart; i < aTokens.size(); i++)
	{
		const string &s = aTokens[i].mText;
		if (depth == 0 && s == aText)
			return i;
		if (s == "(" || s == "<" || s == "[" || s == "{")
			depth++;
		if (s == ")" || s == ">" || s == "]" || s == "}")
			depth--;
	}
	return aTokens.size();
}

// Convert a c++ type to what the "C" api uses for it. If aParam is given, the cast it needs is set.
static string convertType(const Tokens &aType, Param *aParam)
{
	string type;
	string qualifier;
	string base;
	string pointers;
	bool isRef = false;
	for (size_t i = 0; i < aType.size(); i++)
	{
		const string &s = aType[i].mText;
		if (i + 1 < aType.size() && aType[i + 1].mText == "::" && s != "std")
		{
			qualifier += s + "::";
			i++;
		}
		else if (s == "*")
		{
			pointers += "*";
		}
		else if (s == "&")
		{
			pointers += "*";
			isRef = true;
		}
		else if (s == "const")
		{
			(pointers.empty() ? type : pointers) += "const ";
		}
		else if (isIdentifier(s[0]) && pointers.empty())
		{
			base += (base.empty() ? "" : " ") + s;
		}
		else
		{
			parseError("type not supported by the C api, near \"" + s + "\"", aType[i].mLine);
		}
	}

	bool known = false;
	if (base == "time")
	{
		base = "double";
		known = true;
	}
	else if (base == "handle")
	{
		base = "unsigned int";
		known = true;
	}
	else if (base == "bool" || base == "result")
	{
		// passed as int, so pointers to them would point to the wrong type
		known = pointers.empty();
		if (base == "bool" && aParam)
			aParam->mCast = "!!"; // avoids a "performance warning" in msvc
		base = "int";
	}
	else
	{
		for (const char *builtin : {"void", "char", "short", "int", "float", "double", "unsigned int", "unsigned char", "unsigned short", "File"})
			known = known || base == builtin;
		for (const Class &c : gClass)
			known = known || (base == c.mName && !pointers.empty());
		for (Struct &s : gStruct)
		{
			if (base == s.mName)
			{
				known = s.mUsed = true;
			}
		}
		for (EnumType &e : gNamespaceEnum)
		{
			if (base == e.mName && pointers.empty())
			{
				known = e.mUsed = true;
				if (aParam)
					aParam->mCast = "(" + qualifier + e.mName + ")";
				base = "unsigned int";
			}
		}
		for (Callback &c : gCallback)
		{
			if (base == c.mName && pointers.empty())
			{
				known = c.mUsed = true;
			}
		}
	}
	if (!known)
		parseError("type not supported by the C api: " + base + " " + pointers, aType.empty() ? 0 : aType[0].mLine);

	if (isRef && aParam)
		aParam->mCast = "*";
	return type + base + (pointers.empty() ? "" : " " + pointers);
}

static vector<Param> parseParams(const Tokens &aTokens)
{
	vector<Param> params;
	size_t start = 0;
	while (start < aTokens.size())
	{
		const size_t end = findTopLevel(aTokens, start, ",");
		const Tokens param(aTokens.begin() + start, aTokens.begin() + end);
		const size_t nameEnd = findTopLevel(param, 0, "=");
		if (nameEnd < 2 || !isIdentifier(param[nameEnd - 1].mText[0]))
			parseError("expected a named parameter", aTokens[start].mLine);

		Param p;
		p.mName = param[nameEnd - 1].mText;
		p.mType = convertType(Tokens(param.begin(), param.begin() + nameEnd - 1), &p);
		for (size_t i = nameEnd + 1; i < param.size(); i++)
			p.mDefault += param[i].mText;
		// memory from outside can't be freed with delete[], and whether it has to stay around is easy to overlook
		if (p.mName == "aTakeOwnership")
			p.mFixed = "false";
		if (p.mName == "aCopy")
			p.mDefault = "true";
		params.push_back(p);
		start = end + 1;
	}
	return params;
}

// Classes which the api doesn't have
static bool isOpaque(const string &aName)
{
	return aName == "AudioCollider" || aName == "AudioAttenuator" || aName == "Fader" || aName == "File";
}

static string withoutPointer(const string &aType)
{
	const size_t start = aType.starts_with("const ") ? 6 : 0;
	const size_t end = aType.find(" *");
	return aType.substr(start, end == string::npos ? end : end - start);
}

static void parseMethod(Class &aClass, Tokens aDecl)
{
	const string doc = aDecl[0].mComment;
	while (!aDecl.empty() && (aDecl[0].mText == "virtual" || aDecl[0].mText == "static" || aDecl[0].mText == "inline" || aDecl[0].mText == "constexpr" ||
	                          aDecl[0].mText == "explicit"))
		aDecl.erase(aDecl.begin());
	if (aDecl.size() > 1 && aDecl[0].mText == "[" && aDecl[1].mText == "[")
		aDecl.erase(aDecl.begin(), aDecl.begin() + findTopLevel(aDecl, 1, "]") + 1);

	const size_t open = findTopLevel(aDecl, 0, "(");
	if (open == aDecl.size() || open == 0 || findTopLevel(aDecl, 0, "=") < open)
		return; // member variable
	if (contains(aDecl, "operator") || contains(aDecl, "~") || contains(aDecl, "delete"))
		return;
	if (contains(aDecl, "."))
		return; // variadic arguments can't be passed on

	Method m;
	m.mDoc = doc;
	m.mName = aDecl[open - 1].mText;
	if (m.mName == "createInstance" || m.mName.ends_with("_internal"))
		return;

	const size_t close = findTopLevel(aDecl, open + 1, ")");
	m.mParam = parseParams(Tokens(aDecl.begin() + open + 1, aDecl.begin() + close));
	m.mHasDefaults = false;
	for (const Param &p : m.mParam)
	{
		if (isOpaque(withoutPointer(p.mType)))
			return;
		m.mHasDefaults = m.mHasDefaults || (!p.mDefault.empty() && p.mFixed.empty());
	}

	if (m.mName == aClass.mName)
	{
		if (m.mDoc == "CTor")
			m.mDoc.clear();
		if (aClass.mHasCtor)
			parseError("more than one constructor", aDecl[open].mLine);
		aClass.mHasCtor = true;
		aClass.mCtor = m;
		return;
	}

	for (const Method &other : aClass.mMethod)
		if (other.mName == m.mName)
			parseError("overloads can't be told apart in the C api: " + m.mName, aDecl[open].mLine);
	const Tokens ret(aDecl.begin(), aDecl.begin() + open - 1);
	m.mRetType = convertType(ret, nullptr);
	if (contains(ret, "bool") || contains(ret, "result"))
		m.mCppRetType = ret.back().mText;
	aClass.mMethod.push_back(m);
}

static EnumType parseEnum()
{
	EnumType type{};
	if (peek().mText != "{")
		type.mName = peek().mText;
	while (!accept("{"))
		next();

	int value = 0;
	while (!accept("}"))
	{
		const Token name = next();
		if (accept("="))
		{
			const bool negative = accept("-");
			const Token t = next();
			char *end;
			value = (int)strtol(t.mText.c_str(), &end, 0);
			if (*end || (peek().mText != "," && peek().mText != "}"))
				parseError("only plain numbers are supported as enum values", t.mLine);
			if (negative)
				value = -value;
		}
		accept(",");
		type.mValue.push_back({name.mText, std::to_string(value++), documentation(name)});
	}
	expect(";");
	return type;
}

static void parseClass(const string &aName, const string &aParent, const string &aDoc)
{
	Class c{};
	c.mDoc = aDoc;
	c.mName = aName;
	c.mParent = aParent;
	c.mFilename = gFilename;
	bool exposed = false;
	while (!accept("}"))
	{
		const string s = peek().mText;
		if (s == "public" || s == "protected" || s == "private")
		{
			next();
			expect(":");
			exposed = s == "public" && !exposed;
		}
		else if (accept("enum"))
		{
			c.mEnum.push_back(parseEnum());
		}
		else if (s == "class" || s == "struct" || s == "union")
		{
			skipType();
		}
		else
		{
			const Tokens decl = readDeclaration();
			if (exposed && s != "friend" && s != "using" && s != "typedef" && s != "template" && s != "static_assert")
				c.mDecl.push_back(decl);
		}
	}
	expect(";");
	gClass.push_back(c);
}

static bool isApiNamespace(const string &aName)
{
	return aName == "SoLoud" || aName == "Loudness";
}

static void parseNamespace(const string &aName)
{
	while (gPos < gToken.size() && !accept("}"))
	{
		const string s = peek().mText;
		const string doc = peek().mComment;
		if (accept(";"))
		{
		}
		else if (accept("namespace"))
		{
			const string name = next().mText;
			expect("{");
			parseNamespace(name);
		}
		else if (accept("enum"))
		{
			gNamespaceEnum.push_back(parseEnum());
		}
		else if (accept("class") || accept("struct"))
		{
			const string name = next().mText;
			string parent;
			if (accept(":"))
			{
				accept("public");
				parent = next().mText;
			}
			if (accept(";"))
				continue;
			// classes in nested namespaces are implementation details, and instances are only reachable through handles
			if (s == "class" && aName == "SoLoud" && name.find("Instance") == string::npos)
			{
				expect("{");
				parseClass(name, parent, doc);
			}
			else if (s == "struct" && aName == "SoLoud")
			{
				expect("{");
				Struct st{name, {}, false};
				while (!accept("}"))
				{
					if (accept("public"))
						expect(":");
					else
					{
						st.mField.push_back(readDeclaration());
						st.mField.back()[0].mComment = documentation(st.mField.back()[0]);
					}
				}
				expect(";");
				gStruct.push_back(st);
			}
			else
			{
				skipType();
			}
		}
		else
		{
			const int line = peek().mLine;
			const Tokens decl = readDeclaration();
			if (decl.empty())
				parseError("expected a declaration", line);
			const size_t open = findTopLevel(decl, 0, "(");
			if (s == "typedef")
			{
				// type (*name)(parameters)
				if (open + 2 < decl.size() && decl[open + 1].mText == "*")
					gCallback.push_back({decl[open + 2].mText, decl, false});
			}
			else if (isApiNamespace(aName) && open < decl.size())
			{
				Class *ns = nullptr;
				for (Class &n : gNamespace)
					if (n.mName == aName && n.mFilename == gFilename)
						ns = &n;
				if (!ns)
				{
					ns = &gNamespace.emplace_back();
					ns->mName = aName;
					ns->mFilename = gFilename;
				}
				ns->mDecl.push_back(decl);
			}
		}
	}
}

static const Class *findClass(const string &aName)
{
	for (const Class &c : gClass)
		if (c.mName == aName)
			return &c;
	return nullptr;
}

// Add the methods a class inherits, unless it overrides them
static void inheritMethods(Class &aClass)
{
	for (const Class *parent = findClass(aClass.mParent); parent; parent = findClass(parent->mParent))
	{
		for (const Method &m : parent->mMethod)
		{
			bool found = false;
			for (const Method &own : aClass.mMethod)
				found = found || own.mName == m.mName;
			if (!found)
				aClass.mMethod.push_back(m);
		}
	}
}

// Classes which are never created through the api, but whose methods are inherited by the ones that are
static bool isBaseClass(const string &aName)
{
	return aName == "Filter" || aName == "AudioSource";
}

static string structField(const Tokens &aField)
{
	// the size and alignment of the members have to match, so bools stay bools here
	const string &type = aField[0].mText;
	if (type == "std")
	{
		// std::array<type, size> name
		const size_t comma = findTopLevel(aField, 4, ",");
		if (aField[2].mText != "array" || comma + 4 != aField.size())
			parseError("struct member not supported by the C api", aField[0].mLine);
		return convertType(Tokens(aField.begin() + 4, aField.begin() + comma), nullptr) + " " + aField[comma + 3].mText + "[" + aField[comma + 1].mText + "]";
	}
	if (type == "bool" && aField.size() == 2)
		return "bool " + aField[1].mText;
	return convertType(Tokens(aField.begin(), aField.end() - 1), nullptr) + " " + aField.back().mText;
}

struct Output
{
	string mHeader;
	string mSource;
	string mCs;
};

static vector<string> splitLines(const string &aText)
{
	vector<string> lines;
	size_t start = 0;
	while (start < aText.size())
	{
		const size_t end = std::min(aText.find('\n', start), aText.size());
		lines.push_back(aText.substr(start, end - start));
		start = end + 1;
	}
	return lines;
}

// Drop the sentences which are about a parameter that isn't there
static string withoutSentences(const string &aDoc, const char *aWord)
{
	if (aDoc.find(aWord) == string::npos)
		return aDoc;
	string text = aDoc;
	std::replace(text.begin(), text.end(), '\n', ' ');
	string out;
	size_t start = 0;
	while (start < text.size())
	{
		size_t end = text.find(". ", start);
		end = end == string::npos ? text.size() : end + 2;
		const string sentence = text.substr(start, end - start);
		if (sentence.find(aWord) == string::npos)
			out += sentence;
		start = end;
	}
	while (out.ends_with(" "))
		out.pop_back();
	return out;
}

static string cDoc(const string &aDoc, const string &aIndent)
{
	string out;
	for (const string &line : splitLines(withoutSentences(aDoc, "aTakeOwnership")))
		out += aIndent + "//" + (line.empty() ? "" : " ") + line + "\n";
	return out;
}

static string cEnumName(string aPrefix, const string &aName)
{
	for (char &c : aPrefix)
		c = (char)toupper((unsigned char)c);
	return aPrefix + "_" + aName;
}

// Find the value that a c++ name stands for in a class. Returns the class whose name it is prefixed with in the "C" api, or an empty string.
static string findEnumValue(const string &aClass, const string &aName, string *aValue)
{
	const size_t qualifier = aName.rfind("::");
	const string name = qualifier == string::npos ? aName : aName.substr(qualifier + 2);
	const string owner = qualifier == string::npos ? aClass : aName.substr(0, qualifier);
	for (const Class &c : gClass)
		if (c.mName == owner)
			for (const EnumType &e : c.mEnum)
				for (const Enum &v : e.mValue)
					if (v.mName == name)
						return *aValue = v.mValue, c.mName;
	for (const EnumType &e : gNamespaceEnum)
		for (const Enum &v : e.mValue)
			if (v.mName == name)
				return *aValue = v.mValue, "Soloud";
	return "";
}

static string cDefault(const string &aClass, const Param &aParam)
{
	const string &value = aParam.mDefault;
	if (value == "nullptr")
		return "NULL";
	if (value == "true" || value == "false")
		return value == "true" ? "1" : "0";
	string number;
	const string prefix = findEnumValue(aClass, value, &number);
	return prefix.empty() ? value : cEnumName(prefix, value.substr(value.rfind(':') + 1));
}

// The parameter lists of a "C" function, and what it passes on to the c++ one
static void emitParams(const string &aClass, const Method &aMethod, bool aEx, string &aHeader, string &aSource, string &aArgs)
{
	// parameters which aren't there come last, so the ones before them can't be left to their defaults in c++
	bool passDefaults = false;
	for (const Param &p : aMethod.mParam)
		passDefaults = passDefaults || !p.mFixed.empty();

	for (const Param &p : aMethod.mParam)
	{
		string arg = p.mCast + p.mName;
		if (!p.mFixed.empty())
		{
			arg = p.mFixed;
		}
		else if (!aEx && !p.mDefault.empty())
		{
			if (!passDefaults)
				continue;
			arg = p.mDefault;
		}
		else
		{
			aHeader += (aHeader.empty() ? "" : ", ") + p.mType + " " + p.mName + (p.mDefault.empty() ? "" : " /* = " + cDefault(aClass, p) + " */");
			aSource += (aSource.empty() ? "" : ", ") + p.mType + " " + p.mName;
		}
		aArgs += (aArgs.empty() ? "" : ", ") + arg;
	}
}

static void emitCtor(Output &aOut, const string &aClass, const Method &aCtor, bool aEx)
{
	const string name = aClass + (aEx ? "_createEx" : "_create");
	string headerParams;
	string sourceParams;
	string args;
	emitParams(aClass, aCtor, aEx, headerParams, sourceParams, args);
	aOut.mHeader += (aEx ? "" : cDoc(aCtor.mDoc, "")) + aClass + " * " + name + "(" + (headerParams.empty() ? "void" : headerParams) + ");\n";
	aOut.mSource +=
	    "void * " + name + "(" + sourceParams + ")\n{\n\treturn (void *)new (std::nothrow) " + aClass + (args.empty() ? "" : "(" + args + ")") + ";\n}\n\n";
}

static void emitMethod(Output &aOut, const string &aClass, const Method &aMethod, bool aEx, bool aIsFree)
{
	const string name = (aClass == "SoLoud" ? "Soloud" : aClass) + "_" + aMethod.mName + (aEx ? "Ex" : "");
	string headerParams = aIsFree ? "" : aClass + " * a" + aClass;
	string sourceParams = aIsFree ? "" : "void * aClassPtr";
	string args;
	emitParams(aClass, aMethod, aEx, headerParams, sourceParams, args);
	aOut.mHeader += (aEx ? "" : cDoc(aMethod.mDoc, "")) + aMethod.mRetType + " " + name + "(" + (headerParams.empty() ? "void" : headerParams) + ");\n";
	aOut.mSource += aMethod.mRetType + " " + name + "(" + sourceParams + ")\n{\n\t" + (aIsFree ? "" : aClass + " * cl = (" + aClass + " *)aClassPtr;\n\t") +
	                (aMethod.mRetType == "void" ? "" : "return ") + (aIsFree ? aClass + "::" : "cl->") + aMethod.mName + "(" + args + ");\n}\n\n";
}

static const char *const gFileHeader = "/* **************************************************\n"
                                       " *  WARNING: this is a generated file. Do not edit. *\n"
                                       " *  Any edits will be overwritten by the generator. *\n"
                                       " ************************************************** */\n"
                                       "\n"
                                       "/*\n"
                                       "SoLoud audio engine\n"
                                       "Copyright (c) 2013-2020 Jari Komppa\n"
                                       "\n"
                                       "This software is provided 'as-is', without any express or implied\n"
                                       "warranty. In no event will the authors be held liable for any damages\n"
                                       "arising from the use of this software.\n"
                                       "\n"
                                       "Permission is granted to anyone to use this software for any purpose,\n"
                                       "including commercial applications, and to alter it and redistribute it\n"
                                       "freely, subject to the following restrictions:\n"
                                       "\n"
                                       "   1. The origin of this software must not be misrepresented; you must not\n"
                                       "   claim that you wrote the original software. If you use this software\n"
                                       "   in a product, an acknowledgment in the product documentation would be\n"
                                       "   appreciated but is not required.\n"
                                       "\n"
                                       "   2. Altered source versions must be plainly marked as such, and must not be\n"
                                       "   misrepresented as being the original software.\n"
                                       "\n"
                                       "   3. This notice may not be removed or altered from any source\n"
                                       "   distribution.\n"
                                       "*/\n"
                                       "\n"
                                       "/* " VERSION " */\n"
                                       "\n";

static const char *const gApiNotes =
    "/*\n"
    " * - Objects are created with X_create and destroyed with X_destroy. X_create returns NULL if there isn't enough memory. A source can be\n"
    " *   played any number of times at once, and destroying it stops it. A filter has to outlive the sources, busses and engines it is set on.\n"
    " * - A source belongs to one engine at a time: playing it on another one stops it on the first.\n"
    " * - Functions with optional parameters come in two versions: X_y leaves them at the defaults which X_yEx has in its comments.\n"
    " * - Any kind of source can be passed as an AudioSource, and any kind of filter as a Filter.\n"
    " * - Unless noted otherwise, functions that return an int return an error code (SOLOUD_SO_NO_ERROR, which is 0, on success), or 0 and 1\n"
    " *   for no and yes.\n"
    " * - The documentation is that of the C++ API: what it calls y() or X::y() is X_y() here, and the constants have a prefix as well.\n"
    " * - Memory passed to a function always stays the caller's. It is copied if necessary, unless aCopy is 0.\n"
    " */\n";

static void emitEnum(string &aHeader, const string &aPrefix, const EnumType &aEnum)
{
	for (const Enum &e : aEnum.mValue)
		aHeader += cDoc(e.mDoc, "\t") + "\t" + cEnumName(aPrefix, e.mName) + " = " + e.mValue + ",\n";
}

// An enum which has a type of its own in the C# bindings
struct CsEnum
{
	const char *mOwner; // the class it is in, or an empty string
	const char *mEnum;
	const char *mName;         // empty to leave it out
	vector<const char *> mUse; // the parameters, functions and struct members that are of this type, optionally only in a certain class
};

static const vector<CsEnum> gCsEnum = {
    {"",                     "SOLOUD_ERRORS",      "Result",           {"aErrorCode"}                                    },
    {"",                     "SAMPLE_FORMAT",      "SampleFormat",     {"aFormat"}                                       },
    {"Soloud",               "BACKENDS",           "Backend",          {"aBackend", "getBackendId", "backend"}           },
    {"Soloud",               "FLAGS",              "InitFlags",        {"Soloud::aFlags"}                                },
    {"Soloud",               "WAVEFORM",           "Waveform",         {"aWaveform"}                                     },
    {"Soloud",               "RESAMPLER",          "Resampler",        {"aResampler", "getResampler", "getMainResampler"}},
    {"AudioSource",          "FLAGS",              "",                 {}                                                }, // set through functions
    {"AudioSource",          "ATTENUATION_MODELS", "AttenuationModel", {"aAttenuationModel"}                             },
    {"Filter",               "PARAMTYPE",          "FilterParamType",  {"getParamType"}                                  },
    {"BiquadResonantFilter", "FILTERTYPE",         "BiquadFilterType", {"BiquadResonantFilter::aType"}                   },
    {"Noise",                "NOISETYPES",         "NoiseType",        {"Noise::aType"}                                  },
    {"Sfxr",                 "SFXR_PRESETS",       "SfxrPreset",       {"aPresetNo"}                                     },
    {"Speech",               "KLATT_WAVEFORM",     "SpeechWaveform",   {"aBaseWaveform"}                                 },
    {"WavStream",            "FLAGS",              "WavStreamFlags",   {"WavStream::aFlags"}                             },
};

// How many floats the visualization functions (the only ones that return a float pointer) return
#define VISUALIZATION_SIZE "256"

static const char *const gCsHeader = R"(// <auto-generated/>

// C# bindings to the C API in the soloud library (built with BUILD_SHARED_LIBS). Needs .NET Standard 2.1 or later.
//
// Objects are only destroyed by Dispose, never by the garbage collector, because the engine uses them in the background: disposing of a source stops
// it. A filter is kept alive until everything that it is set on is disposed of. A source belongs to one engine at a time: playing it on another one
// stops it on the first.

#pragma warning disable 1573, 1591 // not everything is documented

using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;

namespace SoLoud
{

public class SoloudException : Exception
{
	public Result Result { get; }

	public SoloudException(Result result) : base("SoLoud error: " + result)
	{
		Result = result;
	}
}

public static class ResultExtensions
{
	/// <summary>Throw a SoloudException if something failed.</summary>
	public static void ThrowIfFailed(this Result result)
	{
		if (result != Result.NoError)
			throw new SoloudException(result);
	}
}

public abstract class SoloudObject : IDisposable
{
	internal const string DLL = "soloud";

	private readonly IntPtr mHandle;
	private int mUsers = 1;
	private bool mDisposed;
	private Dictionary<uint, SoloudObject> mAttached;

	internal SoloudObject(IntPtr handle)
	{
		mHandle = handle != IntPtr.Zero ? handle : throw new OutOfMemoryException();
	}

	/// <summary>The native object, for calling the C API directly.</summary>
	public IntPtr Handle => !mDisposed ? mHandle : throw new ObjectDisposedException(GetType().Name);

	internal abstract void Destroy(IntPtr handle);

	/// <summary>Keep another object alive until this one is gone, or has something else in the same slot.</summary>
	internal void Attach(uint slot, SoloudObject other)
	{
		mAttached ??= new Dictionary<uint, SoloudObject>();
		mAttached.TryGetValue(slot, out SoloudObject previous);
		mAttached[slot] = other;
		if (other != null)
			other.mUsers++;
		previous?.Release();
	}

	private void Release()
	{
		if (--mUsers > 0)
			return;
		Destroy(mHandle);
		if (mAttached == null)
			return;
		foreach (SoloudObject other in mAttached.Values)
			other?.Release();
	}

	public void Dispose()
	{
		if (mDisposed)
			return;
		mDisposed = true;
		Release();
	}

	internal static string DecodeString(byte[] bytes)
	{
		if (bytes == null)
			return "";
		int end = Array.IndexOf(bytes, (byte)0);
		return Encoding.UTF8.GetString(bytes, 0, end < 0 ? bytes.Length : end);
	}
}
)";

// "someName" or "SOME_NAME" -> "SomeName"
static string csPascalCase(const string &aName)
{
	const bool constant = std::none_of(aName.begin(), aName.end(), [](unsigned char c) { return islower(c); });
	string out;
	bool upper = true;
	for (const char c : aName)
	{
		if (c != '_')
			out += (char)(upper ? toupper((unsigned char)c) : constant ? tolower((unsigned char)c) : c);
		upper = c == '_';
	}
	return out;
}

// Drop the hungarian prefix: "aName", "pName" and "ppName" -> "name"
static string csParamName(const string &aName)
{
	size_t start = 0;
	if (aName[0] == 'a')
		start = 1;
	while (start < 2 && aName[start] == 'p')
		start++;
	string out = isupper((unsigned char)aName[start]) ? aName.substr(start) : aName;
	out[0] = (char)tolower((unsigned char)out[0]);
	return out;
}

static string csCallbackName(const string &aName)
{
	return csPascalCase(aName.ends_with("Type") ? aName.substr(0, aName.size() - 4) : aName);
}

static const CsEnum *findCsEnum(const string &aOwner, const EnumType &aEnum)
{
	for (const CsEnum &e : gCsEnum)
		if (aOwner == e.mOwner && aEnum.mName == e.mEnum)
			return &e;
	return nullptr;
}

static const EnumType &findEnumType(const CsEnum &aEnum)
{
	const Class *owner = findClass(aEnum.mOwner);
	for (const EnumType &e : owner ? owner->mEnum : gNamespaceEnum)
		if (e.mName == aEnum.mEnum)
			return e;
	fprintf(stderr, "gCsEnum: there is no %s in \"%s\"\n", aEnum.mEnum, aEnum.mOwner);
	exit(1);
}

// The enum that a parameter, the return value of a function or a struct member is of, if any
static const CsEnum *csEnumOf(const string &aClass, const string &aName)
{
	for (const CsEnum &e : gCsEnum)
		for (const char *use : e.mUse)
			if (aName == use || aClass + "::" + aName == use)
				return &e;
	return nullptr;
}

static string csEnumValueName(const EnumType &aEnum, const string &aName)
{
	// drop a prefix that they all have in common
	size_t prefix = aName.find('_') + 1;
	for (const Enum &e : aEnum.mValue)
		if (e.mName.compare(0, prefix, aName, 0, prefix) != 0)
			prefix = 0;
	if (aName.starts_with("SO_"))
		prefix = 3;
	return csPascalCase(aName.substr(prefix));
}

// Replace c++ names in documentation with what they are called in C#
static string csDocText(const string &aText, const Method *aMethod)
{
	string out;
	size_t i = 0;
	while (i < aText.size())
	{
		if (!isIdentifier(aText[i]))
		{
			const char c = aText[i++];
			out += c == '&' ? "&amp;" : c == '<' ? "&lt;" : c == '>' ? "&gt;" : string(1, c);
			continue;
		}
		const size_t start = i;
		while (i < aText.size() && isIdentifier(aText[i]))
			i++;
		string word = aText.substr(start, i - start);
		if (aText.compare(i, 2, "::") == 0 && word == "Soloud")
		{
			i += 2;
			continue;
		}

		const bool camelCase = islower((unsigned char)word[0]) && std::any_of(word.begin(), word.end(), [](unsigned char c) { return isupper(c); });
		string name;
		if (aMethod)
			for (const Param &p : aMethod->mParam)
				if (p.mName == word)
					name = csParamName(word);
		if (word.size() > 1 && word[0] == 'a' && isupper((unsigned char)word[1]))
			name = csParamName(word);
		if (camelCase || aText[i] == '(')
			for (const Class &c : gClass)
				for (const Method &m : c.mMethod)
					if (m.mName == word)
						name = csPascalCase(word);
		if (camelCase)
			for (const Struct &s : gStruct)
				for (const Tokens &field : s.mField)
					if (field.back().mText == word)
						name = csPascalCase(word);
		for (const CsEnum &e : gCsEnum)
		{
			if (word == e.mEnum && word != "FLAGS")
				name = e.mName;
			if (string(e.mName) == "Result")
				for (const Enum &v : findEnumType(e).mValue)
					if (v.mName == word)
						name = "Result." + csEnumValueName(findEnumType(e), word);
		}
		if (word == "NULL")
			name = "null";
		out += name.empty() ? word : name;
	}
	return out;
}

// Turn documentation into xml. aPublicParams are the parameters that the C# function has.
static string csDoc(const string &aDoc, const string &aIndent, const Method *aMethod = nullptr, const string &aPublicParams = "")
{
	string summary;
	vector<std::pair<string, string>> params;
	string returns;
	vector<string> remarks;
	string section;
	string param;
	bool newParagraph = true;
	const vector<string> lines = splitLines(withoutSentences(withoutSentences(aDoc, "aTakeOwnership"), "aCopy"));
	const auto append = [](string &aTo, const string &aLine) { aTo += (aTo.empty() ? "" : " ") + aLine; };
	for (size_t i = 0; i < lines.size(); i++)
	{
		const size_t first = lines[i].find_first_not_of(' ');
		if (first == string::npos)
		{
			newParagraph = true;
			continue;
		}
		const string line = csDocText(lines[i].substr(first), aMethod);
		if (i + 1 < lines.size() && lines[i + 1].starts_with("---"))
		{
			section = lines[i++];
			newParagraph = true;
			continue;
		}
		if (section == "Parameters")
		{
			if (first == 0)
			{
				// name, name (direction)
				param = line.substr(0, line.find(" ("));
			}
			else
			{
				size_t start = 0;
				while (start < param.size())
				{
					const size_t end = std::min(param.find(", ", start), param.size());
					const string name = param.substr(start, end - start);
					if ((aPublicParams + ",").find(" " + name + ",") != string::npos || (aPublicParams + " ").find(" " + name + " ") != string::npos)
					{
						if (params.empty() || std::none_of(params.begin(), params.end(), [&](const auto &p) { return p.first == name; }))
							params.push_back({name, ""});
						for (auto &p : params)
							if (p.first == name)
								append(p.second, line);
					}
					start = end + 2;
				}
			}
		}
		else if (section == "Return Value")
		{
			append(returns, line);
		}
		else if (section.empty() && (remarks.empty() && (!newParagraph || summary.empty())))
		{
			append(summary, line);
		}
		else
		{
			if (newParagraph)
				remarks.push_back(section == "Thread Safety" ? "Thread safety:" : "");
			append(remarks.back(), line);
		}
		newParagraph = false;
	}

	string out;
	if (!summary.empty())
		out += aIndent + "/// <summary>" + summary + "</summary>\n";
	// what the engine keeps to itself is copied here
	for (const auto &[name, text] : params)
		out += aIndent + "/// <param name=\"" + name + "\">" + withoutSentences(text, "internal storage") + "</param>\n";
	if (!returns.empty())
		out += aIndent + "/// <returns>" + returns + "</returns>\n";
	if (!remarks.empty())
	{
		out += aIndent + "/// <remarks>\n";
		for (const string &r : remarks)
			out += aIndent + "/// <para>" + withoutSentences(r, "internal storage") + "</para>\n";
		out += aIndent + "/// </remarks>\n";
	}
	return out;
}

// A parameter list, in all the forms that the C# bindings need it in
struct CsParams
{
	string mPublic; // of the public method
	string mNative; // of the imported function
	string mArgs;   // what the public method passes to the imported function
	string mAfter;  // statements that have to follow the call
	string mFields; // members that the statements need
};

// The C# equivalent of a type which is passed by value. Empty if there is none.
static string csValueType(const string &aType)
{
	if (aType == "unsigned int")
		return "uint";
	if (aType == "unsigned char")
		return "byte";
	if (aType == "unsigned short")
		return "ushort";
	if (aType == "void *")
		return "IntPtr";
	for (const char *same : {"void", "short", "int", "float", "double"})
		if (aType == same)
			return aType;
	for (const Struct &s : gStruct)
		if (aType == s.mName)
			return aType;
	for (const Callback &c : gCallback)
		if (aType == c.mName)
			return csCallbackName(aType);
	return "";
}

static string csDefault(const string &aClass, const Param &aParam)
{
	const string &value = aParam.mDefault;
	if (value == "nullptr")
		return "null";
	if (aParam.mCast == "!!")
		return value == "0" || value == "false" ? "false" : "true";
	string number;
	if (findEnumValue(aClass, value, &number).empty())
		return value;
	const CsEnum *type = csEnumOf(aClass, aParam.mName);
	return type ? string(type->mName) + "." + csEnumValueName(findEnumType(*type), value.substr(value.rfind(':') + 1)) : number;
}

static CsParams csParams(const string &aClass, const string &aFunction, const vector<Param> &aParam)
{
	CsParams out;
	bool hasArray = false;
	for (size_t i = 0; i < aParam.size(); i++)
	{
		const Param &p = aParam[i];
		if (!p.mFixed.empty())
			continue;
		const string name = csParamName(p.mName);
		const bool isPointer = p.mType.ends_with("*");
		const string target = withoutPointer(p.mType);
		const string value = csValueType(p.mType);
		const string targetValue = csValueType(target);
		string defaultValue = p.mDefault.empty() ? "" : csDefault(aClass, p);
		string publicParam;
		string nativeParam;
		string arg = name;
		if (hasArray && p.mName == "aCopy")
		{
			// the engine can't keep a pointer to managed memory
			nativeParam = "bool " + name;
			arg = "true";
		}
		else if (p.mCast == "!!")
		{
			publicParam = nativeParam = "bool " + name; // marshalled as a 32-bit int by default
		}
		else if (const CsEnum *type = isPointer ? nullptr : csEnumOf(aClass, p.mName))
		{
			publicParam = nativeParam = string(type->mName) + " " + name;
		}
		else if (!value.empty())
		{
			publicParam = nativeParam = value + " " + name;
			if (p.mName == "aUserdata")
				defaultValue = "default"; // delegates don't need it
			for (const Callback &c : gCallback)
			{
				if (p.mType != c.mName)
					continue;
				// native code doesn't keep delegates alive
				const string field = "m" + csPascalCase(aFunction) + "Callback";
				out.mFields += "\tprivate static " + value + " " + field + ";\n\n";
				out.mAfter += "\t\t" + field + " = " + name + ";\n";
			}
		}
		else if (p.mType == "const char *")
		{
			publicParam = "string " + name;
			nativeParam = "[MarshalAs(UnmanagedType.LPUTF8Str)] string " + name;
		}
		else if (p.mType == "void *const *")
		{
			publicParam = nativeParam = "IntPtr[] " + name;
		}
		else if (isPointer && findClass(target))
		{
			publicParam = target + " " + name;
			nativeParam = "IntPtr " + name;
			arg += p.mCast == "*" ? ".Handle" : "?.Handle ?? IntPtr.Zero";
			if (target == "Filter" && i > 0 && aParam[i - 1].mName == "aFilterId")
				// otherwise, the one before is still in use
				out.mAfter += "\t\tif (ret == Result.NoError)\n\t\t\tAttach(" + csParamName(aParam[i - 1].mName) + ", " + name + ");\n";
		}
		else if (p.mType == target + " **" && !targetValue.empty() && i + 1 < aParam.size() && aParam[i + 1].mType == "unsigned int *")
		{
			// an array owned by the engine, and its size
			const string count = csParamName(aParam[++i].mName);
			publicParam = "out " + target + "[] " + name;
			nativeParam = "out IntPtr " + name + ", out uint " + count;
			arg = "out IntPtr " + name + "Ptr, out uint " + count;
			out.mAfter += "\t\t" + name + " = new " + target + "[" + count + "];\n\t\tfor (int i = 0; i < " + name + ".Length; i++)\n\t\t\t" + name +
			              "[i] = Marshal.PtrToStructure<" + target + ">(" + name + "Ptr + i * Marshal.SizeOf<" + target + ">());\n";
		}
		else if (p.mType == target + " *" && !targetValue.empty() && (p.mCast == "*" || p.mName[0] == 'p'))
		{
			publicParam = nativeParam = "out " + targetValue + " " + name;
			arg = "out " + name;
			defaultValue.clear(); // they can't be optional
		}
		else if (isPointer && !targetValue.empty() && i + 1 < aParam.size() && aParam[i + 1].mType == "unsigned int")
		{
			// spans can be made from arrays, and from parts of them
			publicParam = "ReadOnlySpan<" + targetValue + "> " + name;
			nativeParam = "ref " + targetValue + " " + name + ", uint " + csParamName(aParam[++i].mName);
			arg = "ref MemoryMarshal.GetReference(" + name + "), (uint)" + name + ".Length";
			hasArray = true;
		}
		else
		{
			parseError("parameter of " + aClass + "::" + aFunction + " not supported by the C# bindings: " + p.mType + " " + p.mName, 0);
		}

		if (!publicParam.empty())
			out.mPublic += (out.mPublic.empty() ? "" : ", ") + publicParam + (defaultValue.empty() ? "" : " = " + defaultValue);
		out.mNative += (out.mNative.empty() ? "" : ", ") + nativeParam;
		out.mArgs += (out.mArgs.empty() ? "" : ", ") + arg;
	}
	return out;
}

static string csReturnType(const string &aClass, const Method &aMethod)
{
	if (aMethod.mCppRetType == "bool")
		return "bool";
	if (aMethod.mCppRetType == "result")
		return "Result";
	if (aMethod.mRetType == "const char *")
		return "string";
	if (aMethod.mRetType == "float *")
		return "float[]";
	if (const CsEnum *type = csEnumOf(aClass, aMethod.mName))
		return type->mName;
	const string type = csValueType(aMethod.mRetType);
	if (type.empty())
		parseError("return type of " + aMethod.mName + " not supported by the C# bindings: " + aMethod.mRetType, 0);
	return type;
}

static string csSignature(const string &aClass, const Method &aMethod)
{
	return csReturnType(aClass, aMethod) + " " + csPascalCase(aMethod.mName) + "(" + csParams(aClass, aMethod.mName, aMethod.mParam).mPublic + ")";
}

static string csImport(const string &aRetType, const string &aName, const string &aParams)
{
	return "\n\t[DllImport(DLL, CallingConvention = CallingConvention.Cdecl)]\n\tprivate static extern " + aRetType + " " + aName + "(" + aParams + ");\n\n";
}

static void emitCsMethod(string &aCs, const string &aClass, const Method &aMethod, bool aIsFree, const string &aModifier)
{
	const string name = (aClass == "SoLoud" ? "Soloud" : aClass) + "_" + aMethod.mName + (aMethod.mHasDefaults ? "Ex" : "");
	const CsParams params = csParams(aClass, aMethod.mName, aMethod.mParam);
	const string type = csReturnType(aClass, aMethod);
	const bool isPointer = aMethod.mRetType.ends_with("*");
	const string separator = aIsFree || params.mNative.empty() ? "" : ", ";

	string call = name + "(" + (aIsFree ? "" : "Handle") + separator + params.mArgs + ")";
	if (type == "string")
		call = "Marshal.PtrToStringUTF8(" + call + ")";

	string body;
	if (type == "float[]")
		body = "\t\tfloat[] ret = new float[" VISUALIZATION_SIZE "];\n\t\tMarshal.Copy(" + call + ", ret, 0, ret.Length);\n\t\treturn ret;\n";
	else if (type == "void")
		body = "\t\t" + call + ";\n" + params.mAfter;
	else if (params.mAfter.empty())
		body = "\t\treturn " + call + ";\n";
	else
		body = "\t\t" + type + " ret = " + call + ";\n" + params.mAfter + "\t\treturn ret;\n";

	aCs += csImport(isPointer ? "IntPtr" : type, name, (aIsFree ? "" : "IntPtr handle") + separator + params.mNative);
	aCs += params.mFields + csDoc(aMethod.mDoc, "\t", &aMethod, params.mPublic);
	aCs += "\tpublic " + aModifier + csSignature(aClass, aMethod) + "\n\t{\n" + body + "\t}\n";
}

static void emitCsClass(string &aCs, const Class &aClass)
{
	const string &name = aClass.mName;
	// the closest ancestor whose methods it overrides, which isn't always its direct parent
	const Class *base = findClass(aClass.mParent);
	while (base && !isBaseClass(base->mName))
		base = findClass(base->mParent);

	aCs += "\n" + csDoc(aClass.mDoc, "") + "public " + (isBaseClass(name) ? "abstract " : "") + "class " + name + " : " + (base ? base->mName : "SoloudObject") +
	       "\n{\n";
	// the ones without a type of their own are indices
	for (const EnumType &e : aClass.mEnum)
		if (!findCsEnum(name, e))
			for (const Enum &v : e.mValue)
				aCs += csDoc(v.mDoc, "\t") + "\tpublic const int " + csPascalCase(v.mName) + " = " + v.mValue + ";\n";

	if (isBaseClass(name))
	{
		aCs += "\tinternal " + name + "(IntPtr handle) : base(handle)\n\t{\n\t}\n";
		for (const Method &m : aClass.mMethod)
			aCs += "\n" + csDoc(m.mDoc, "\t", &m) + "\tpublic abstract " + csSignature(name, m) + ";\n";
		aCs += "}\n";
		return;
	}

	const string create = name + (aClass.mCtor.mHasDefaults ? "_createEx" : "_create");
	const CsParams params = csParams(name, name, aClass.mCtor.mParam);
	aCs += csImport("IntPtr", create, params.mNative) + csDoc(aClass.mCtor.mDoc, "\t", &aClass.mCtor);
	aCs += "\tpublic " + name + "(" + params.mPublic + ") : base(" + create + "(" + params.mArgs + "))\n\t{\n\t}\n";
	aCs += csImport("void", name + "_destroy", "IntPtr handle");
	aCs += "\tinternal override void Destroy(IntPtr handle)\n\t{\n\t\t" + name + "_destroy(handle);\n\t}\n";

	for (const Method &m : aClass.mMethod)
	{
		string modifier;
		if (base)
		{
			for (const Method &other : base->mMethod)
				if (csSignature(base->mName, other) == csSignature(name, m))
					modifier = "override ";
		}
		emitCsMethod(aCs, name, m, false, modifier);
	}
	if (name == "Soloud")
	{
		for (const Class &n : gNamespace)
			for (const Method &m : n.mMethod)
				if (n.mName == "SoLoud")
					emitCsMethod(aCs, n.mName, m, true, "static ");
	}
	aCs += "}\n";
}

static string generateCs()
{
	string cs = gCsHeader;
	for (const CsEnum &type : gCsEnum)
	{
		const EnumType &e = findEnumType(type);
		if (!type.mName[0])
			continue;
		cs += string("\n") + (string(type.mEnum) == "FLAGS" ? "[Flags]\n" : "") + "public enum " + type.mName + "\n{\n";
		for (const Enum &v : e.mValue)
			if (!v.mName.ends_with("_MAX")) // a count
				cs += csDoc(v.mDoc, "\t") + "\t" + csEnumValueName(e, v.mName) + " = " + v.mValue + ",\n";
		cs += "}\n";
	}

	for (const Struct &s : gStruct)
	{
		if (!s.mUsed)
			continue;
		cs += "\n[StructLayout(LayoutKind.Sequential)]\npublic struct " + s.mName + "\n{\n";
		for (const Tokens &tokens : s.mField)
		{
			const string field = structField(tokens);
			const size_t size = field.find('[');
			const string declaration = field.substr(0, size);
			const size_t nameStart = declaration.find_last_of(" *") + 1;
			const string cName = declaration.substr(nameStart);
			const string name = csPascalCase(cName);
			const string doc = csDoc(tokens[0].mComment, "\t");
			string type = declaration.substr(0, nameStart);
			while (type.ends_with(" "))
				type.pop_back();
			if (type == "char" && size != string::npos)
			{
				// decoded by hand, because strings inside of structs can't be marshalled as utf-8
				cs += "\t[MarshalAs(UnmanagedType.ByValArray, SizeConst = " + field.substr(size + 1, field.size() - size - 2) + ")]\n\tprivate byte[] m" + name +
				      ";\n" + doc + "\tpublic string " + name + " => SoloudObject.DecodeString(m" + name + ");\n";
			}
			else if (type == "bool")
			{
				cs += doc + "\t[MarshalAs(UnmanagedType.I1)]\n\tpublic bool " + name + ";\n";
			}
			else if (const CsEnum *enumType = csEnumOf(s.mName, cName))
			{
				cs += doc + "\tpublic " + enumType->mName + " " + name + ";\n";
			}
			else if (size == string::npos && !csValueType(type).empty())
			{
				cs += doc + "\tpublic " + csValueType(type) + " " + name + ";\n";
			}
			else
			{
				parseError("member of " + s.mName + " not supported by the C# bindings: " + field, 0);
			}
		}
		cs += "}\n";
	}

	for (const Callback &c : gCallback)
	{
		if (!c.mUsed)
			continue;
		// return type (*name)(parameters)
		const size_t open = findTopLevel(c.mDecl, 0, "(");
		const size_t paramsOpen = findTopLevel(c.mDecl, open + 1, ")") + 1;
		const string ret = csValueType(convertType(Tokens(c.mDecl.begin() + 1, c.mDecl.begin() + open), nullptr));
		if (ret.empty())
			parseError("return type of " + c.mName + " not supported by the C# bindings", c.mDecl[0].mLine);
		const CsParams params = csParams("", c.mName, parseParams(Tokens(c.mDecl.begin() + paramsOpen + 1, c.mDecl.end() - 1)));
		cs += "\n" + csDoc(c.mDecl[0].mComment, "") + "[UnmanagedFunctionPointer(CallingConvention.Cdecl)]\npublic delegate " + ret + " " + csCallbackName(c.mName) +
		      "(" + params.mNative + ");\n";
	}

	for (const Class &c : gClass)
		if (!isOpaque(c.mName))
			emitCsClass(cs, c);

	for (const Class &n : gNamespace)
	{
		if (n.mName == "SoLoud")
			continue;
		cs += "\npublic static class " + n.mName + "\n{\n\tprivate const string DLL = SoloudObject.DLL;\n";
		for (const Method &m : n.mMethod)
			emitCsMethod(cs, n.mName, m, true, "static ");
		cs += "}\n";
	}

	// no empty lines at the start of a block
	for (size_t i = cs.find("{\n\n\t"); i != string::npos; i = cs.find("{\n\n\t", i))
		cs.erase(i + 1, 1);
	return cs + "\n} // namespace SoLoud\n";
}

static Output generate()
{
	Output out;
	out.mHeader = string(gFileHeader) + gApiNotes +
	              "\n"
	              "#ifndef SOLOUD_C_H_INCLUDED\n"
	              "#define SOLOUD_C_H_INCLUDED\n"
	              "\n"
	              "#include <stdbool.h>\n"
	              "\n"
	              "#ifdef __cplusplus\n"
	              "extern \"C\" {\n"
	              "#endif\n";
	out.mSource = gFileHeader + string("#include <new>\n\n");

	for (const char *file : gIncludeFile)
		out.mSource += "#include \"" + string(file) + "\"\n";
	out.mSource += "\nusing namespace SoLoud;\n\nextern \"C\"\n{\n\n";

	out.mHeader += "// Collected enumerations\nenum SOLOUD_ENUMS\n{\n";
	for (const Class &c : gClass)
		for (const EnumType &e : c.mEnum)
			emitEnum(out.mHeader, c.mName, e);
	for (const EnumType &e : gNamespaceEnum)
		if (e.mUsed || e.mName == "SOLOUD_ERRORS") // what results are, although they aren't declared as such
			emitEnum(out.mHeader, "Soloud", e);
	out.mHeader += "};\n\n// Object types. The base classes are void, so that pointers to what is derived from them convert implicitly.\n";
	for (const Class &c : gClass)
	{
		if (isBaseClass(c.mName))
			out.mHeader += "typedef void " + c.mName + ";\n";
		else if (!isOpaque(c.mName))
			out.mHeader += "typedef struct " + c.mName + " " + c.mName + ";\n";
	}

	for (const Struct &s : gStruct)
	{
		if (!s.mUsed)
			continue;
		out.mHeader += "\ntypedef struct " + s.mName + "\n{\n";
		for (const Tokens &field : s.mField)
			out.mHeader += cDoc(field[0].mComment, "\t") + "\t" + structField(field) + ";\n";
		out.mHeader += "} " + s.mName + ";\n";
	}

	for (const Callback &c : gCallback)
	{
		if (!c.mUsed)
			continue;
		out.mHeader += "\n" + cDoc(c.mDecl[0].mComment, "");
		for (const Token &t : c.mDecl)
			out.mHeader += t.mText + " ";
		out.mHeader += ";\n";
	}

	for (const Class &c : gClass)
	{
		if (isBaseClass(c.mName) || isOpaque(c.mName))
			continue;

		out.mHeader += "\n/*\n * " + c.mName + "\n */\nvoid " + c.mName + "_destroy(" + c.mName + " * a" + c.mName + ");\n";
		out.mSource += "void " + c.mName + "_destroy(void * aClassPtr)\n{\n\tdelete (" + c.mName + " *)aClassPtr;\n}\n\n";

		if (!c.mHasCtor)
			parseError("no public constructor in " + c.mName, 0);
		emitCtor(out, c.mName, c.mCtor, false);
		if (c.mCtor.mHasDefaults)
			emitCtor(out, c.mName, c.mCtor, true);

		for (const Method &m : c.mMethod)
		{
			emitMethod(out, c.mName, m, false, false);
			if (m.mHasDefaults)
				emitMethod(out, c.mName, m, true, false);
		}
	}

	out.mHeader += "\n/*\n * Free functions\n */\n";
	for (const Class &n : gNamespace)
	{
		for (const Method &m : n.mMethod)
		{
			emitMethod(out, n.mName, m, false, true);
			if (m.mHasDefaults)
				emitMethod(out, n.mName, m, true, true);
		}
	}

	out.mHeader += "\n#ifdef __cplusplus\n} // extern \"C\"\n#endif\n\n#endif // SOLOUD_C_H_INCLUDED\n";
	out.mSource += "} // extern \"C\"\n";
	out.mCs = generateCs();
	return out;
}

static void writeFile(const string &aFilename, const string &aData)
{
	FILE *f = fopen(aFilename.c_str(), "wb");
	if (!f || fwrite(aData.data(), 1, aData.size(), f) != aData.size() || fclose(f) != 0)
	{
		fprintf(stderr, "Can't write %s\n", aFilename.c_str());
		exit(1);
	}
}

int main(int argc, char **argv)
{
	if (argc != 2)
	{
		printf(VERSION "\n"
		               "\n"
		               "Usage: %s <path to the soloud repository>\n"
		               "\n"
		               "Generates the 'C' api wrapper code and the C# bindings to it from the headers in include/.\n"
		               "Note that this overwrites include/soloud_c.h, src/c_api/soloud_c.cpp and src/c_api/soloud.cs.\n",
		       argv[0]);
		return 1;
	}
	const string root = string(argv[1]) + "/";

	for (const char *file : gIncludeFile)
	{
		gFilename = root + "include/" + file;
		gToken = tokenize(loadFile(gFilename));
		gPos = 0;
		parseNamespace("");
	}

	for (Class &c : gClass)
	{
		if (isOpaque(c.mName))
			continue;
		gFilename = c.mFilename;
		for (const Tokens &decl : c.mDecl)
			parseMethod(c, decl);
	}
	for (Class &n : gNamespace)
	{
		gFilename = n.mFilename;
		for (const Tokens &decl : n.mDecl)
			parseMethod(n, decl);
	}
	for (Class &c : gClass)
		inheritMethods(c);

	const Output out = generate();
	writeFile(root + "include/soloud_c.h", out.mHeader);
	writeFile(root + "src/c_api/soloud_c.cpp", out.mSource);
	writeFile(root + "src/c_api/soloud.cs", out.mCs);
	return 0;
}
