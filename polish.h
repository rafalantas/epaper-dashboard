// Polskie znaki na wbudowanej czcionce 6x8 (Seeed_GFX, tylko ASCII).
// Litera bazowa jest drukowana zwykla czcionka, a znak diakrytyczny dorysowany
// pikselami skalowanymi o biezacy rozmiar tekstu. Nie wymaga nowych czcionek,
// nie zmienia szerokosci komorki (6*size), wiec uklad ekranu pozostaje bez zmian.
#pragma once
#include <Arduino.h>

enum PlMark : uint8_t { PL_NONE, PL_ACUTE, PL_DOT, PL_OGONEK, PL_STROKE };

struct PlGlyph { char base; PlMark mark; };

// Mapuje dwubajtowy kod UTF-8 polskiej litery (c1 c2) na litere bazowa i znak.
static bool plLookup(uint8_t c1, uint8_t c2, PlGlyph& g) {
  switch ((c1 << 8) | c2) {
    case 0xC485: g = {'a', PL_OGONEK}; return true;  // ą
    case 0xC484: g = {'A', PL_OGONEK}; return true;  // Ą
    case 0xC487: g = {'c', PL_ACUTE};  return true;  // ć
    case 0xC486: g = {'C', PL_ACUTE};  return true;  // Ć
    case 0xC499: g = {'e', PL_OGONEK}; return true;  // ę
    case 0xC498: g = {'E', PL_OGONEK}; return true;  // Ę
    case 0xC582: g = {'l', PL_STROKE}; return true;  // ł
    case 0xC581: g = {'L', PL_STROKE}; return true;  // Ł
    case 0xC584: g = {'n', PL_ACUTE};  return true;  // ń
    case 0xC583: g = {'N', PL_ACUTE};  return true;  // Ń
    case 0xC3B3: g = {'o', PL_ACUTE};  return true;  // ó
    case 0xC393: g = {'O', PL_ACUTE};  return true;  // Ó
    case 0xC59B: g = {'s', PL_ACUTE};  return true;  // ś
    case 0xC59A: g = {'S', PL_ACUTE};  return true;  // Ś
    case 0xC5BA: g = {'z', PL_ACUTE};  return true;  // ź
    case 0xC5B9: g = {'Z', PL_ACUTE};  return true;  // Ź
    case 0xC5BC: g = {'z', PL_DOT};    return true;  // ż
    case 0xC5BB: g = {'Z', PL_DOT};    return true;  // Ż
  }
  return false;
}

// Rysuje znak diakrytyczny w komorce 6x8 zaczynajacej sie w (x, y).
// Wielkie litery zajmuja wiersze 0..6, male 2..7, wiec znak nad wielka litera
// trafia w wiersze -2..-1 (przerwa nad tekstem), a nad mala w wiersze 0..1.
template <typename Gfx>
static void plDrawMark(Gfx& g, int x, int y, int size, char base, PlMark mark, uint16_t fg) {
  const bool upper = base >= 'A' && base <= 'Z';
  auto px = [&](int cx, int cy) { g.fillRect(x + cx * size, y + cy * size, size, size, fg); };
  switch (mark) {
    case PL_ACUTE: {
      const int r = upper ? -2 : 0;   // wielkie: wiersze -2..-1, male: 0..1
      px(3, r); px(2, r + 1);
      break;
    }
    case PL_DOT: {
      px(2, upper ? -1 : 0);
      break;
    }
    case PL_OGONEK: {
      px(4, 7); px(5, 8);
      break;
    }
    case PL_STROKE: {
      // Ukosna kreska przez litere (ł przecina trzon w kolumnie 2, Ł dochodzi do trzonu w kolumnie 0).
      if (upper) { px(-1, 5); px(1, 3); px(2, 2); }   // trzon w kolumnie 0 jest juz czarny
      else       { px(1, 4); px(2, 3); px(3, 2); }
      break;
    }
    default: break;
  }
}

// Drukuje tekst UTF-8 z polskimi znakami. Zastepuje epd.print(...) tam, gdzie
// tekst zawiera polskie litery. Kolor tekstu musi byc taki sam jak ustawiony
// przez setTextColor (domyslnie czarny na bialym).
template <typename Gfx>
static void printPl(Gfx& g, const char* s, int size, uint16_t fg = 0x0000) {
  g.setTextSize(size);
  char one[2] = {0, 0};
  while (*s) {
    const uint8_t c = (uint8_t)*s;
    PlGlyph gl;
    if (c >= 0xC0 && s[1] && plLookup(c, (uint8_t)s[1], gl)) {
      const int x = g.getCursorX(), y = g.getCursorY();
      one[0] = gl.base;
      g.print(one);
      plDrawMark(g, x, y, size, gl.base, gl.mark, fg);
      s += 2;
    } else if (c < 0x80) {
      one[0] = (char)c;
      g.print(one);
      s++;
    } else {
      s++;  // nieznany bajt UTF-8: pomijamy
    }
  }
}

// Dlugosc tekstu w znakach (kazda polska litera = 1 komorka).
static int plLength(const char* s) {
  int n = 0;
  for (; *s; s++) if (((uint8_t)*s & 0xC0) != 0x80) n++;
  return n;
}
