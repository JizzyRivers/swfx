// SPDX-License-Identifier: GPL-3.0-only
// Controller schemes: which pad input does what in a SWF. The built-in ones are written the same way as
// controls.ini beside the program, which adds more or replaces one of the same name.
//   [name]  about=text   lstick=pointer|arrows|wasd|off   a, b, x, y, white, lt, rt, up, down, left, right
// Each takes keys and clicks joined by +: click, space, enter, shift, ctrl, up, down, left, right, a-z, 0-9.
// The right stick always moves the pointer.
#pragma once
#include <ctype.h>
#include <stdlib.h>
#include <string>
#include <vector>

namespace swfx
{
	namespace controls
	{
		enum Input { A, B, X, Y, WHITE, LT, RT, UP, DOWN, LEFT, RIGHT, INPUTS };
		enum Stick { STICK_OFF, STICK_POINTER, STICK_ARROWS, STICK_WASD };
		const int CLICK = 256;

		struct Scheme
		{
			std::string name, about;
			Stick stick = STICK_ARROWS;
			std::vector<int> does[INPUTS];
		};

		static const char* const kBuiltIn =
			"[mouse]\nabout=Point and click. Left stick moves the mouse, A clicks.\n"
			"lstick=pointer\na=click\nrt=click\nb=space\nx=enter\nup=up\ndown=down\nleft=left\nright=right\n"
			"[arrows]\nabout=Arrow key games. Stick or d-pad moves, A is space, right trigger clicks.\n"
			"lstick=arrows\na=space+click\nb=z\nx=x\ny=c\nlt=shift\nrt=click\nwhite=enter\nup=up\ndown=down\nleft=left\nright=right\n"
			"[wasd-aim]\nabout=Move with WASD, aim with the right stick, right trigger fires.\n"
			"lstick=wasd\na=space+click\nb=e\nx=r\ny=q\nlt=shift\nrt=click\nwhite=enter\nup=1\nright=2\ndown=3\nleft=4\n"
			"[z-x-keys]\nabout=Arrows to move, A is Z, B is X.\n"
			"lstick=arrows\na=z\nb=x\nx=space\ny=c\nlt=shift\nrt=click\nwhite=enter\nup=up\ndown=down\nleft=left\nright=right\n";

		inline int action(const std::string& word)
		{
			if (word == "click") return CLICK;
			if (word == "space") return 32;
			if (word == "enter") return 13;
			if (word == "shift") return 16;
			if (word == "ctrl") return 17;
			if (word == "left") return 37;
			if (word == "up") return 38;
			if (word == "right") return 39;
			if (word == "down") return 40;
			if (word.size() == 1 && isalnum((unsigned char) word[0])) return toupper((unsigned char) word[0]);
			return 0;
		}

		inline void parse(const std::string& text, std::vector<Scheme>& out)
		{
			static const char* const names[INPUTS] = { "a", "b", "x", "y", "white", "lt", "rt", "up", "down", "left", "right" };
			Scheme* s = 0;
			for (size_t at = 0; at < text.size(); )
			{
				size_t end = text.find('\n', at);
				if (end == std::string::npos) end = text.size();
				std::string line = text.substr(at, end - at);
				at = end + 1;
				while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
				if (line.size() > 2 && line[0] == '[' && line.back() == ']')
				{
					std::string name = line.substr(1, line.size() - 2);
					s = 0;
					for (size_t i = 0; i < out.size(); i++)
						if (out[i].name == name) { out[i] = Scheme(); s = &out[i]; }
					if (!s) { out.push_back(Scheme()); s = &out.back(); }
					s->name = name;
					continue;
				}
				size_t eq = line.find('=');
				if (!s || eq == std::string::npos || line[0] == '#') continue;
				std::string key = line.substr(0, eq), value = line.substr(eq + 1);
				if (key == "about") s->about = value;
				else if (key == "lstick")
					s->stick = value == "pointer" ? STICK_POINTER : value == "wasd" ? STICK_WASD : value == "off" ? STICK_OFF : STICK_ARROWS;
				else
					for (int i = 0; i < INPUTS; i++)
					{
						if (key != names[i]) continue;
						s->does[i].clear();
						for (size_t from = 0; from <= value.size(); )
						{
							size_t plus = value.find('+', from);
							if (plus == std::string::npos) plus = value.size();
							int code = action(value.substr(from, plus - from));
							if (code) s->does[i].push_back(code);
							from = plus + 1;
						}
					}
			}
		}
	}
}
