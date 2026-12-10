#include <gint/display.h>
#include <gint/keyboard.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#define MAX_DOC_SIZE    24576
#define MAX_FILES       16
#define SCREEN_W        128
#define SCREEN_H        64
#define CHAR_W          6
#define LINE_H          10
#define MAX_MATH_DEPTH  8

typedef struct {
	int w;
	int above; /* píxeles sobre la línea base y (>= 0) */
	int below; /* píxeles debajo de la línea base y (>= 8 para texto normal) */
} math_metrics_t;

static char *doc_buf = NULL;
static int   doc_len = 0;

static char file_list[MAX_FILES][32];
static int  file_count = 0;

static const char *demo_md =
	"# Demo Markdown + Math\n\n"
	"## Cuadratica y Raices\n"
	"Solucion de $ax^2 + bx + c = 0$:\n\n"
	"$$x = \\frac{-b \\pm \\sqrt{b^2 - 4ac}}{2a}$$\n\n"
	"Raiz cubica: $\\sqrt[3]{x^2 + 1}$ y binomio $\\binom{n}{k}$.\n\n"
	"---\n\n"
	"## Calculo y Funciones\n"
	"- Integral: $\\int_0^{\\pi} \\sin(x)\\,dx = 2$\n"
	"- Limite: $\\lim_{x \\to 0} \\frac{\\sin x}{x} = 1$\n"
	"- Suma: $\\sum_{i=1}^{n} i = \\frac{n(n+1)}{2}$\n"
	"- Producto: $\\prod_{k=1}^{n} k = n!$\n"
	"- Logaritmo: $\\ln(e^x) = x$, $\\cos^2\\theta + \\sin^2\\theta = 1$\n\n"
	"## Matrices y Casos\n"
	"$$A = \\begin{pmatrix} a & b \\\\ c & d \\end{pmatrix}, \\quad |x| = \\begin{cases} x & x \\geq 0 \\\\ -x & x < 0 \\end{cases}$$\n\n"
	"> Pulsa [EXIT] para volver.\n";

static int ends_with_ci(const char *s, const char *ext)
{
	size_t ls = strlen(s), le = strlen(ext);
	if (ls < le) return 0;
	for (size_t i = 0; i < le; i++) {
		if (tolower((unsigned char)s[ls - le + i]) != tolower((unsigned char)ext[i]))
			return 0;
	}
	return 1;
}

/* Normaliza caracteres UTF-8 comunes (español y tipografía) a ASCII legible */
static void normalize_utf8(char *buf, int *len_out)
{
	int r = 0, w = 0;
	int n = *len_out;
	while (r < n) {
		unsigned char c = (unsigned char)buf[r];
		if (c == 0xC3 && r + 1 < n) {
			unsigned char c2 = (unsigned char)buf[r + 1];
			char rep = '?';
			switch (c2) {
				case 0xA1: rep = 'a'; break; /* á */
				case 0xA9: rep = 'e'; break; /* é */
				case 0xAD: rep = 'i'; break; /* í */
				case 0xB3: rep = 'o'; break; /* ó */
				case 0xBA: rep = 'u'; break; /* ú */
				case 0xBC: rep = 'u'; break; /* ü */
				case 0xB1: rep = 'n'; break; /* ñ */
				case 0x81: rep = 'A'; break; /* Á */
				case 0x89: rep = 'E'; break; /* É */
				case 0x8D: rep = 'I'; break; /* Í */
				case 0x93: rep = 'O'; break; /* Ó */
				case 0x9A: rep = 'U'; break; /* Ú */
				case 0x9C: rep = 'U'; break; /* Ü */
				case 0x91: rep = 'N'; break; /* Ñ */
				case 0x97: rep = 'x'; break; /* × */
				case 0xB7: rep = '/'; break; /* ÷ */
			}
			buf[w++] = rep;
			r += 2;
		} else if (c == 0xC2 && r + 1 < n) {
			unsigned char c2 = (unsigned char)buf[r + 1];
			if (c2 == 0xBF) buf[w++] = '?';      /* ¿ */
			else if (c2 == 0xA1) buf[w++] = '!'; /* ¡ */
			else if (c2 == 0xB0) buf[w++] = 'o'; /* ° */
			else if (c2 == 0xB7) buf[w++] = '.'; /* · */
			else if (c2 == 0xB2) buf[w++] = '2'; /* ² */
			else if (c2 == 0xB3) buf[w++] = '3'; /* ³ */
			else buf[w++] = ' ';
			r += 2;
		} else if (c == 0xE2 && r + 2 < n) {
			unsigned char c2 = (unsigned char)buf[r + 1];
			unsigned char c3 = (unsigned char)buf[r + 2];
			if (c2 == 0x80 && (c3 == 0x93 || c3 == 0x94)) buf[w++] = '-';      /* – — */
			else if (c2 == 0x80 && (c3 == 0x98 || c3 == 0x99)) buf[w++] = '\''; /* ‘ ’ */
			else if (c2 == 0x80 && (c3 == 0x9C || c3 == 0x9D)) buf[w++] = '"';  /* “ ” */
			else if (c2 == 0x88 && c3 == 0x92) buf[w++] = '-';                  /* − */
			else buf[w++] = ' ';
			r += 3;
		} else {
			buf[w++] = (char)c;
			r++;
		}
	}
	buf[w] = '\0';
	*len_out = w;
}

static void scan_files(void)
{
	file_count = 0;
	DIR *d = opendir("/");
	if (!d) return;
	struct dirent *ent;
	while ((ent = readdir(d)) != NULL && file_count < MAX_FILES) {
		if (ends_with_ci(ent->d_name, ".md") || ends_with_ci(ent->d_name, ".txt")) {
			strncpy(file_list[file_count], ent->d_name, 31);
			file_list[file_count][31] = '\0';
			file_count++;
		}
	}
	closedir(d);
}

static int load_file(const char *name)
{
	if (!doc_buf) return 0;
	char path[40];
	snprintf(path, sizeof(path), "/%s", name);
	FILE *f = fopen(path, "rb");
	if (!f) return 0;
	doc_len = (int)fread(doc_buf, 1, MAX_DOC_SIZE - 1, f);
	doc_buf[doc_len] = '\0';
	fclose(f);
	normalize_utf8(doc_buf, &doc_len);
	return 1;
}

static void load_demo(void)
{
	if (!doc_buf) return;
	strncpy(doc_buf, demo_md, MAX_DOC_SIZE - 1);
	doc_buf[MAX_DOC_SIZE - 1] = '\0';
	doc_len = (int)strlen(doc_buf);
}

/* Dibuja delimitadores escalables (paréntesis, corchetes, llaves, barras) */
static int draw_tall_delim(int x, int y_top, int y_bot, char kind, int draw)
{
	int h = y_bot - y_top;
	if (h < 8) h = 8;
	int mid = y_top + h / 2;

	if (kind == '(') {
		if (draw) {
			dline(x + 2, y_top, x + 1, y_top + 2, C_BLACK);
			dline(x + 1, y_top + 2, x + 1, y_bot - 2, C_BLACK);
			dline(x + 1, y_bot - 2, x + 2, y_bot, C_BLACK);
		}
		return 4;
	}
	if (kind == ')') {
		if (draw) {
			dline(x, y_top, x + 1, y_top + 2, C_BLACK);
			dline(x + 1, y_top + 2, x + 1, y_bot - 2, C_BLACK);
			dline(x + 1, y_bot - 2, x, y_bot, C_BLACK);
		}
		return 4;
	}
	if (kind == '[') {
		if (draw) {
			dline(x + 1, y_top, x + 1, y_bot, C_BLACK);
			dline(x + 1, y_top, x + 3, y_top, C_BLACK);
			dline(x + 1, y_bot, x + 3, y_bot, C_BLACK);
		}
		return 5;
	}
	if (kind == ']') {
		if (draw) {
			dline(x + 2, y_top, x + 2, y_bot, C_BLACK);
			dline(x, y_top, x + 2, y_top, C_BLACK);
			dline(x, y_bot, x + 2, y_bot, C_BLACK);
		}
		return 5;
	}
	if (kind == '|') {
		if (draw) dline(x + 1, y_top, x + 1, y_bot, C_BLACK);
		return 4;
	}
	if (kind == '{') {
		if (draw) {
			dline(x + 3, y_top, x + 2, y_top + 1, C_BLACK);
			dline(x + 2, y_top + 1, x + 2, mid - 1, C_BLACK);
			dline(x + 2, mid - 1, x, mid, C_BLACK);
			dline(x, mid, x + 2, mid + 1, C_BLACK);
			dline(x + 2, mid + 1, x + 2, y_bot - 1, C_BLACK);
			dline(x + 2, y_bot - 1, x + 3, y_bot, C_BLACK);
		}
		return 5;
	}
	if (kind == '}') {
		if (draw) {
			dline(x, y_top, x + 1, y_top + 1, C_BLACK);
			dline(x + 1, y_top + 1, x + 1, mid - 1, C_BLACK);
			dline(x + 1, mid - 1, x + 3, mid, C_BLACK);
			dline(x + 3, mid, x + 1, mid + 1, C_BLACK);
			dline(x + 1, mid + 1, x + 1, y_bot - 1, C_BLACK);
			dline(x + 1, y_bot - 1, x, y_bot, C_BLACK);
		}
		return 5;
	}
	return 0;
}

/* Dibuja una integral individual en (x, y) de altura h */
static void draw_single_int(int x, int y, int h, int iw)
{
	int cx = x + iw / 2;
	dline(cx + 1, y, cx + 2, y, C_BLACK);
	dline(cx, y + 1, cx, y + h - 2, C_BLACK);
	dline(cx - 2, y + h - 1, cx - 1, y + h - 1, C_BLACK);
}

/* Dibuja símbolos matemáticos vectoriales escalables (altura h) desde 0 */
static int draw_vector_sym(int x, int y, int h, const char *cmd, int draw)
{
	int w = (h * 3) / 4;
	if (w < 5) w = 5;

	/* --- Operadores grandes --- */
	if (strcmp(cmd, "\\sum") == 0 || strcmp(cmd, "\\Sigma") == 0) {
		if (draw) {
			int mid_y = y + h / 2;
			int mid_x = x + w / 2;
			dline(x, y, x + w - 1, y, C_BLACK);
			dline(x, y, mid_x, mid_y, C_BLACK);
			dline(mid_x, mid_y, x, y + h - 1, C_BLACK);
			dline(x, y + h - 1, x + w - 1, y + h - 1, C_BLACK);
		}
		return w + 2;
	}
	if (strcmp(cmd, "\\prod") == 0 || strcmp(cmd, "\\Pi") == 0) {
		if (draw) {
			dline(x, y, x + w - 1, y, C_BLACK);
			dline(x + 1, y, x + 1, y + h - 1, C_BLACK);
			dline(x + w - 2, y, x + w - 2, y + h - 1, C_BLACK);
		}
		return w + 2;
	}
	if (strcmp(cmd, "\\int") == 0) {
		int iw = h / 2;
		if (iw < 5) iw = 5;
		if (draw) draw_single_int(x, y, h, iw);
		return iw + 2;
	}
	if (strcmp(cmd, "\\oint") == 0) {
		int iw = h / 2;
		if (iw < 6) iw = 6;
		if (draw) {
			draw_single_int(x, y, h, iw);
			dcircle(x + iw / 2, y + h / 2, 2, C_NONE, C_BLACK);
		}
		return iw + 2;
	}
	if (strcmp(cmd, "\\iint") == 0) {
		int iw = h / 2;
		if (iw < 5) iw = 5;
		if (draw) {
			draw_single_int(x, y, h, iw);
			draw_single_int(x + 4, y, h, iw);
		}
		return iw + 6;
	}
	if (strcmp(cmd, "\\iiint") == 0) {
		int iw = h / 2;
		if (iw < 5) iw = 5;
		if (draw) {
			draw_single_int(x, y, h, iw);
			draw_single_int(x + 4, y, h, iw);
			draw_single_int(x + 8, y, h, iw);
		}
		return iw + 10;
	}

	/* --- Griegas minúsculas --- */
	if (strcmp(cmd, "\\pi") == 0) {
		if (draw) {
			int py = y + h / 3;
			dline(x, py, x + w - 1, py, C_BLACK);
			dline(x + 1, py, x + 1, y + h - 1, C_BLACK);
			dline(x + w - 2, py, x + w - 2, y + h - 1, C_BLACK);
		}
		return w + 2;
	}
	if (strcmp(cmd, "\\alpha") == 0) {
		if (draw) {
			dline(x + 1, y + 2, x + 3, y + 2, C_BLACK);
			dline(x, y + 3, x, y + h - 3, C_BLACK);
			dline(x + 1, y + h - 2, x + 3, y + h - 2, C_BLACK);
			dline(x + 3, y + 2, x + w - 1, y + h - 2, C_BLACK);
			dline(x + 3, y + h - 2, x + w - 1, y + 2, C_BLACK);
		}
		return w + 2;
	}
	if (strcmp(cmd, "\\beta") == 0) {
		if (draw) {
			dline(x + 1, y + 1, x + 1, y + h, C_BLACK);
			dline(x + 1, y + 1, x + 3, y + 1, C_BLACK);
			dpixel(x + 4, y + 2, C_BLACK);
			dline(x + 1, y + 3, x + 3, y + 3, C_BLACK);
			dline(x + 4, y + 4, x + 4, y + 6, C_BLACK);
			dline(x + 1, y + 7, x + 3, y + 7, C_BLACK);
		}
		return w + 1;
	}
	if (strcmp(cmd, "\\gamma") == 0) {
		if (draw) {
			dline(x, y + 2, x + w / 2, y + h - 2, C_BLACK);
			dline(x + w - 1, y + 2, x + w / 2, y + h - 2, C_BLACK);
			dline(x + w / 2, y + h - 2, x + w / 2, y + h, C_BLACK);
		}
		return w + 1;
	}
	if (strcmp(cmd, "\\delta") == 0) {
		if (draw) {
			dline(x + 2, y + 1, x + 4, y + 1, C_BLACK);
			dpixel(x + 1, y + 2, C_BLACK);
			dline(x + 2, y + 3, x + 4, y + 4, C_BLACK);
			dline(x + 1, y + 4, x + 1, y + 6, C_BLACK);
			dline(x + 4, y + 4, x + 4, y + 6, C_BLACK);
			dline(x + 2, y + 7, x + 3, y + 7, C_BLACK);
		}
		return w + 1;
	}
	if (strcmp(cmd, "\\varepsilon") == 0 || strcmp(cmd, "\\epsilon") == 0) {
		if (draw) {
			int my = y + h / 2;
			dline(x + 1, y + 1, x + w - 1, y + 1, C_BLACK);
			dline(x, y + 2, x, y + h - 2, C_BLACK);
			dline(x + 1, my, x + w - 2, my, C_BLACK);
			dline(x + 1, y + h - 1, x + w - 1, y + h - 1, C_BLACK);
		}
		return w + 1;
	}
	if (strcmp(cmd, "\\eta") == 0) {
		if (draw) {
			dline(x + 1, y + 2, x + 1, y + h - 2, C_BLACK);
			dline(x + 1, y + 2, x + w - 2, y + 2, C_BLACK);
			dline(x + w - 2, y + 2, x + w - 2, y + h, C_BLACK);
		}
		return w + 1;
	}
	if (strcmp(cmd, "\\theta") == 0 || strcmp(cmd, "\\vartheta") == 0) {
		if (draw) {
			dline(x + 1, y + 1, x + 3, y + 1, C_BLACK);
			dline(x, y + 2, x, y + h - 2, C_BLACK);
			dline(x + 4, y + 2, x + 4, y + h - 2, C_BLACK);
			dline(x + 1, y + h - 1, x + 3, y + h - 1, C_BLACK);
			dline(x + 1, y + h / 2, x + 3, y + h / 2, C_BLACK);
		}
		return w + 1;
	}
	if (strcmp(cmd, "\\lambda") == 0) {
		if (draw) {
			dline(x + 1, y, x + w - 1, y + h - 1, C_BLACK);
			dline(x + w / 2, y + h / 2, x, y + h - 1, C_BLACK);
		}
		return w + 2;
	}
	if (strcmp(cmd, "\\mu") == 0) {
		if (draw) {
			dline(x + 1, y + 2, x + 1, y + h + 1, C_BLACK);
			dline(x + 1, y + h - 2, x + w - 2, y + h - 2, C_BLACK);
			dline(x + w - 2, y + 2, x + w - 2, y + h - 1, C_BLACK);
		}
		return w + 1;
	}
	if (strcmp(cmd, "\\rho") == 0) {
		if (draw) {
			dline(x + 1, y + 3, x + 1, y + h, C_BLACK);
			dline(x + 2, y + 2, x + 3, y + 2, C_BLACK);
			dline(x + 4, y + 3, x + 4, y + 5, C_BLACK);
			dline(x + 2, y + 6, x + 3, y + 6, C_BLACK);
		}
		return w + 1;
	}
	if (strcmp(cmd, "\\sigma") == 0) {
		if (draw) {
			dline(x + 1, y + 2, x + w - 1, y + 2, C_BLACK);
			dline(x, y + 3, x, y + 6, C_BLACK);
			dline(x + 3, y + 3, x + 3, y + 6, C_BLACK);
			dline(x + 1, y + 7, x + 2, y + 7, C_BLACK);
		}
		return w + 1;
	}
	if (strcmp(cmd, "\\tau") == 0) {
		if (draw) {
			dline(x, y + 2, x + w - 1, y + 2, C_BLACK);
			dline(x + w / 2, y + 2, x + w / 2, y + h - 1, C_BLACK);
			dpixel(x + w / 2 + 1, y + h - 1, C_BLACK);
		}
		return w + 1;
	}
	if (strcmp(cmd, "\\phi") == 0 || strcmp(cmd, "\\varphi") == 0) {
		if (draw) {
			int cx = x + 2;
			dline(cx, y, cx, y + h, C_BLACK);
			dline(x, y + 3, x, y + 5, C_BLACK);
			dline(x + 4, y + 3, x + 4, y + 5, C_BLACK);
			dline(x + 1, y + 2, x + 3, y + 2, C_BLACK);
			dline(x + 1, y + 6, x + 3, y + 6, C_BLACK);
		}
		return w + 1;
	}
	if (strcmp(cmd, "\\chi") == 0) {
		if (draw) {
			dline(x + 1, y + 1, x + w - 2, y + h - 1, C_BLACK);
			dline(x + w - 2, y + 1, x + 1, y + h - 1, C_BLACK);
		}
		return w + 1;
	}
	if (strcmp(cmd, "\\psi") == 0) {
		if (draw) {
			int cx = x + 2;
			dline(cx, y + 1, cx, y + h, C_BLACK);
			dline(x, y + 2, x, y + 5, C_BLACK);
			dline(x + 4, y + 2, x + 4, y + 5, C_BLACK);
			dline(x + 1, y + 6, x + 3, y + 6, C_BLACK);
		}
		return w + 1;
	}
	if (strcmp(cmd, "\\omega") == 0) {
		if (draw) {
			int my = y + h - 2;
			int mx = x + w / 2;
			dline(x, y + 2, x + 1, my, C_BLACK);
			dline(x + 1, my, mx, y + h / 2, C_BLACK);
			dline(mx, y + h / 2, x + w - 2, my, C_BLACK);
			dline(x + w - 2, my, x + w - 1, y + 2, C_BLACK);
		}
		return w + 2;
	}

	/* --- Griegas mayúsculas --- */
	if (strcmp(cmd, "\\Delta") == 0) {
		if (draw) {
			dline(x + w / 2, y + 1, x, y + h - 1, C_BLACK);
			dline(x + w / 2, y + 1, x + w - 1, y + h - 1, C_BLACK);
			dline(x, y + h - 1, x + w - 1, y + h - 1, C_BLACK);
		}
		return w + 2;
	}
	if (strcmp(cmd, "\\Omega") == 0) {
		if (draw) {
			dline(x + 1, y + 1, x + w - 2, y + 1, C_BLACK);
			dline(x, y + 2, x, y + h - 3, C_BLACK);
			dline(x + w - 1, y + 2, x + w - 1, y + h - 3, C_BLACK);
			dline(x, y + h - 2, x + 1, y + h - 1, C_BLACK);
			dline(x + w - 1, y + h - 2, x + w - 2, y + h - 1, C_BLACK);
			dline(x, y + h - 1, x + 1, y + h - 1, C_BLACK);
			dline(x + w - 2, y + h - 1, x + w - 1, y + h - 1, C_BLACK);
		}
		return w + 2;
	}
	if (strcmp(cmd, "\\Phi") == 0) {
		if (draw) {
			int cx = x + 2;
			dline(cx, y, cx, y + h - 1, C_BLACK);
			dline(x + 1, y, x + 3, y, C_BLACK);
			dline(x + 1, y + h - 1, x + 3, y + h - 1, C_BLACK);
			dline(x, y + 2, x, y + h - 3, C_BLACK);
			dline(x + 4, y + 2, x + 4, y + h - 3, C_BLACK);
			dline(x + 1, y + 2, x + 3, y + 2, C_BLACK);
			dline(x + 1, y + h - 3, x + 3, y + h - 3, C_BLACK);
		}
		return w + 1;
	}
	if (strcmp(cmd, "\\Psi") == 0) {
		if (draw) {
			int cx = x + 2;
			dline(cx, y, cx, y + h - 1, C_BLACK);
			dline(x + 1, y + h - 1, x + 3, y + h - 1, C_BLACK);
			dline(x, y + 1, x, y + 4, C_BLACK);
			dline(x + 4, y + 1, x + 4, y + 4, C_BLACK);
			dline(x + 1, y + 5, x + 3, y + 5, C_BLACK);
		}
		return w + 1;
	}
	if (strcmp(cmd, "\\Gamma") == 0) {
		if (draw) {
			dline(x + 1, y + 1, x + w - 1, y + 1, C_BLACK);
			dline(x + 1, y + 1, x + 1, y + h - 1, C_BLACK);
		}
		return w + 1;
	}
	if (strcmp(cmd, "\\Lambda") == 0) {
		if (draw) {
			dline(x + w / 2, y + 1, x, y + h - 1, C_BLACK);
			dline(x + w / 2, y + 1, x + w - 1, y + h - 1, C_BLACK);
		}
		return w + 2;
	}
	if (strcmp(cmd, "\\Theta") == 0) {
		if (draw) {
			dline(x + 1, y + 1, x + 3, y + 1, C_BLACK);
			dline(x, y + 2, x, y + h - 2, C_BLACK);
			dline(x + 4, y + 2, x + 4, y + h - 2, C_BLACK);
			dline(x + 1, y + h - 1, x + 3, y + h - 1, C_BLACK);
			dline(x + 1, y + h / 2, x + 3, y + h / 2, C_BLACK);
		}
		return w + 1;
	}

	/* --- Cálculo, Física y Operadores --- */
	if (strcmp(cmd, "\\partial") == 0) {
		if (draw) {
			dline(x + 1, y + 1, x + 3, y + 1, C_BLACK);
			dline(x + 4, y + 2, x + 4, y + 6, C_BLACK);
			dline(x + 1, y + 4, x + 3, y + 4, C_BLACK);
			dline(x, y + 5, x, y + 6, C_BLACK);
			dline(x + 1, y + 7, x + 3, y + 7, C_BLACK);
		}
		return w + 1;
	}
	if (strcmp(cmd, "\\nabla") == 0) {
		if (draw) {
			dline(x, y + 1, x + w - 1, y + 1, C_BLACK);
			dline(x, y + 1, x + w / 2, y + h - 1, C_BLACK);
			dline(x + w - 1, y + 1, x + w / 2, y + h - 1, C_BLACK);
		}
		return w + 2;
	}
	if (strcmp(cmd, "\\hbar") == 0) {
		if (draw) {
			int my = y + h / 2;
			dline(x + 1, y, x + 1, y + h - 1, C_BLACK);
			dline(x + 1, my, x + w - 2, my, C_BLACK);
			dline(x + w - 2, my, x + w - 2, y + h - 1, C_BLACK);
			dline(x, y + 2, x + w - 2, y + 1, C_BLACK);
		}
		return w + 1;
	}
	if (strcmp(cmd, "\\infty") == 0) {
		int iw = h + 2;
		if (draw) {
			int cy = y + h / 2;
			int r = h / 4;
			if (r < 2) r = 2;
			dcircle(x + r + 1, cy, r, C_NONE, C_BLACK);
			dcircle(x + iw - r - 1, cy, r, C_NONE, C_BLACK);
		}
		return iw + 2;
	}
	if (strcmp(cmd, "\\pm") == 0) {
		if (draw) {
			int my = y + h / 2 - 1;
			int mx = x + w / 2;
			dline(x + 1, my, x + w - 2, my, C_BLACK);
			dline(mx, my - 2, mx, my + 2, C_BLACK);
			dline(x + 1, y + h - 2, x + w - 2, y + h - 2, C_BLACK);
		}
		return w + 2;
	}
	if (strcmp(cmd, "\\mp") == 0) {
		if (draw) {
			int my = y + h / 2 + 1;
			int mx = x + w / 2;
			dline(x + 1, y + 1, x + w - 2, y + 1, C_BLACK);
			dline(x + 1, my, x + w - 2, my, C_BLACK);
			dline(mx, my - 2, mx, my + 2, C_BLACK);
		}
		return w + 2;
	}
	if (strcmp(cmd, "\\cdot") == 0) {
		if (draw) {
			dpixel(x + 1, y + h / 2, C_BLACK);
			dpixel(x + 2, y + h / 2, C_BLACK);
			dpixel(x + 1, y + h / 2 - 1, C_BLACK);
			dpixel(x + 2, y + h / 2 - 1, C_BLACK);
		}
		return 4;
	}
	if (strcmp(cmd, "\\times") == 0) {
		if (draw) {
			dline(x + 1, y + 2, x + 5, y + 6, C_BLACK);
			dline(x + 5, y + 2, x + 1, y + 6, C_BLACK);
		}
		return 7;
	}
	if (strcmp(cmd, "\\div") == 0) {
		if (draw) {
			int my = y + h / 2;
			dline(x + 1, my, x + 5, my, C_BLACK);
			dpixel(x + 3, my - 2, C_BLACK);
			dpixel(x + 3, my + 2, C_BLACK);
		}
		return 7;
	}
	if (strcmp(cmd, "\\oplus") == 0) {
		if (draw) {
			int cx = x + 3, cy = y + h / 2;
			dcircle(cx, cy, 3, C_NONE, C_BLACK);
			dline(cx - 2, cy, cx + 2, cy, C_BLACK);
			dline(cx, cy - 2, cx, cy + 2, C_BLACK);
		}
		return 8;
	}
	if (strcmp(cmd, "\\otimes") == 0) {
		if (draw) {
			int cx = x + 3, cy = y + h / 2;
			dcircle(cx, cy, 3, C_NONE, C_BLACK);
			dline(cx - 2, cy - 2, cx + 2, cy + 2, C_BLACK);
			dline(cx + 2, cy - 2, cx - 2, cy + 2, C_BLACK);
		}
		return 8;
	}
	if (strcmp(cmd, "\\circ") == 0 || strcmp(cmd, "\\degree") == 0) {
		if (draw) dcircle(x + 2, y + 2, 1, C_NONE, C_BLACK);
		return 5;
	}

	/* --- Relaciones y Comparadores --- */
	if (strcmp(cmd, "\\leq") == 0 || strcmp(cmd, "\\le") == 0) {
		if (draw) {
			dline(x + 5, y + 1, x + 1, y + 3, C_BLACK);
			dline(x + 1, y + 3, x + 5, y + 5, C_BLACK);
			dline(x + 1, y + 7, x + 5, y + 7, C_BLACK);
		}
		return 7;
	}
	if (strcmp(cmd, "\\geq") == 0 || strcmp(cmd, "\\ge") == 0) {
		if (draw) {
			dline(x + 1, y + 1, x + 5, y + 3, C_BLACK);
			dline(x + 5, y + 3, x + 1, y + 5, C_BLACK);
			dline(x + 1, y + 7, x + 5, y + 7, C_BLACK);
		}
		return 7;
	}
	if (strcmp(cmd, "\\neq") == 0 || strcmp(cmd, "\\ne") == 0) {
		if (draw) {
			dline(x + 1, y + 3, x + 5, y + 3, C_BLACK);
			dline(x + 1, y + 5, x + 5, y + 5, C_BLACK);
			dline(x + 5, y + 1, x + 1, y + 7, C_BLACK);
		}
		return 7;
	}
	if (strcmp(cmd, "\\equiv") == 0) {
		if (draw) {
			dline(x + 1, y + 2, x + 5, y + 2, C_BLACK);
			dline(x + 1, y + 4, x + 5, y + 4, C_BLACK);
			dline(x + 1, y + 6, x + 5, y + 6, C_BLACK);
		}
		return 7;
	}
	if (strcmp(cmd, "\\approx") == 0) {
		if (draw) {
			dline(x + 1, y + 3, x + 2, y + 2, C_BLACK);
			dline(x + 2, y + 2, x + 4, y + 3, C_BLACK);
			dpixel(x + 5, y + 2, C_BLACK);
			dline(x + 1, y + 6, x + 2, y + 5, C_BLACK);
			dline(x + 2, y + 5, x + 4, y + 6, C_BLACK);
			dpixel(x + 5, y + 5, C_BLACK);
		}
		return 7;
	}
	if (strcmp(cmd, "\\propto") == 0) {
		if (draw) {
			dcircle(x + 2, y + 4, 2, C_NONE, C_BLACK);
			dline(x + 4, y + 4, x + 6, y + 2, C_BLACK);
			dline(x + 4, y + 4, x + 6, y + 6, C_BLACK);
		}
		return 8;
	}
	if (strcmp(cmd, "\\perp") == 0) {
		if (draw) {
			dline(x + 3, y + 1, x + 3, y + 7, C_BLACK);
			dline(x, y + 7, x + 6, y + 7, C_BLACK);
		}
		return 8;
	}
	if (strcmp(cmd, "\\angle") == 0) {
		if (draw) {
			dline(x + 5, y + 1, x + 1, y + 7, C_BLACK);
			dline(x + 1, y + 7, x + 6, y + 7, C_BLACK);
		}
		return 8;
	}

	/* --- Lógica y Conjuntos --- */
	if (strcmp(cmd, "\\forall") == 0) {
		if (draw) {
			dline(x, y + 1, x + 2, y + 7, C_BLACK);
			dline(x + 4, y + 1, x + 2, y + 7, C_BLACK);
			dline(x + 1, y + 4, x + 3, y + 4, C_BLACK);
		}
		return 6;
	}
	if (strcmp(cmd, "\\exists") == 0) {
		if (draw) {
			dline(x, y + 1, x + 4, y + 1, C_BLACK);
			dline(x + 4, y + 1, x + 4, y + 7, C_BLACK);
			dline(x + 1, y + 4, x + 4, y + 4, C_BLACK);
			dline(x, y + 7, x + 4, y + 7, C_BLACK);
		}
		return 6;
	}
	if (strcmp(cmd, "\\in") == 0) {
		if (draw) {
			dline(x + 2, y + 2, x + 5, y + 2, C_BLACK);
			dline(x + 1, y + 3, x + 1, y + 5, C_BLACK);
			dline(x + 2, y + 6, x + 5, y + 6, C_BLACK);
			dline(x + 1, y + 4, x + 5, y + 4, C_BLACK);
		}
		return 7;
	}
	if (strcmp(cmd, "\\notin") == 0) {
		if (draw) {
			dline(x + 2, y + 2, x + 5, y + 2, C_BLACK);
			dline(x + 1, y + 3, x + 1, y + 5, C_BLACK);
			dline(x + 2, y + 6, x + 5, y + 6, C_BLACK);
			dline(x + 1, y + 4, x + 5, y + 4, C_BLACK);
			dline(x + 5, y + 1, x + 1, y + 7, C_BLACK);
		}
		return 7;
	}
	if (strcmp(cmd, "\\subset") == 0) {
		if (draw) {
			dline(x + 2, y + 2, x + 5, y + 2, C_BLACK);
			dline(x + 1, y + 3, x + 1, y + 5, C_BLACK);
			dline(x + 2, y + 6, x + 5, y + 6, C_BLACK);
		}
		return 7;
	}
	if (strcmp(cmd, "\\subseteq") == 0) {
		if (draw) {
			dline(x + 2, y + 1, x + 5, y + 1, C_BLACK);
			dline(x + 1, y + 2, x + 1, y + 4, C_BLACK);
			dline(x + 2, y + 5, x + 5, y + 5, C_BLACK);
			dline(x + 1, y + 7, x + 5, y + 7, C_BLACK);
		}
		return 7;
	}
	if (strcmp(cmd, "\\cup") == 0) {
		if (draw) {
			dline(x + 1, y + 2, x + 1, y + 5, C_BLACK);
			dline(x + 5, y + 2, x + 5, y + 5, C_BLACK);
			dline(x + 2, y + 6, x + 4, y + 6, C_BLACK);
		}
		return 7;
	}
	if (strcmp(cmd, "\\cap") == 0) {
		if (draw) {
			dline(x + 1, y + 3, x + 1, y + 6, C_BLACK);
			dline(x + 5, y + 3, x + 5, y + 6, C_BLACK);
			dline(x + 2, y + 2, x + 4, y + 2, C_BLACK);
		}
		return 7;
	}
	if (strcmp(cmd, "\\emptyset") == 0 || strcmp(cmd, "\\varnothing") == 0) {
		if (draw) {
			dcircle(x + 3, y + 4, 2, C_NONE, C_BLACK);
			dline(x + 5, y + 1, x + 1, y + 7, C_BLACK);
		}
		return 7;
	}

	/* --- Flechas --- */
	if (strcmp(cmd, "\\uparrow") == 0) {
		if (draw) {
			int cx = x + 2;
			dline(cx, y, cx, y + h - 1, C_BLACK);
			dline(cx, y, cx - 2, y + 2, C_BLACK);
			dline(cx, y, cx + 2, y + 2, C_BLACK);
		}
		return 6;
	}
	if (strcmp(cmd, "\\downarrow") == 0) {
		if (draw) {
			int cx = x + 2;
			dline(cx, y, cx, y + h - 1, C_BLACK);
			dline(cx, y + h - 1, cx - 2, y + h - 3, C_BLACK);
			dline(cx, y + h - 1, cx + 2, y + h - 3, C_BLACK);
		}
		return 6;
	}
	if (strcmp(cmd, "\\rightarrow") == 0 || strcmp(cmd, "\\to") == 0) {
		if (draw) {
			int my = y + h / 2;
			dline(x, my, x + 6, my, C_BLACK);
			dline(x + 4, my - 2, x + 6, my, C_BLACK);
			dline(x + 4, my + 2, x + 6, my, C_BLACK);
		}
		return 8;
	}
	if (strcmp(cmd, "\\leftarrow") == 0 || strcmp(cmd, "\\gets") == 0) {
		if (draw) {
			int my = y + h / 2;
			dline(x, my, x + 6, my, C_BLACK);
			dline(x + 2, my - 2, x, my, C_BLACK);
			dline(x + 2, my + 2, x, my, C_BLACK);
		}
		return 8;
	}
	if (strcmp(cmd, "\\leftrightarrow") == 0) {
		if (draw) {
			int my = y + h / 2;
			dline(x, my, x + 7, my, C_BLACK);
			dline(x + 2, my - 2, x, my, C_BLACK);
			dline(x + 2, my + 2, x, my, C_BLACK);
			dline(x + 5, my - 2, x + 7, my, C_BLACK);
			dline(x + 5, my + 2, x + 7, my, C_BLACK);
		}
		return 9;
	}
	if (strcmp(cmd, "\\mapsto") == 0) {
		if (draw) {
			int my = y + h / 2;
			dline(x, my - 2, x, my + 2, C_BLACK);
			dline(x, my, x + 6, my, C_BLACK);
			dline(x + 4, my - 2, x + 6, my, C_BLACK);
			dline(x + 4, my + 2, x + 6, my, C_BLACK);
		}
		return 8;
	}
	if (strcmp(cmd, "\\Rightarrow") == 0 || strcmp(cmd, "\\implies") == 0) {
		if (draw) {
			int my = y + h / 2;
			dline(x, my - 1, x + 5, my - 1, C_BLACK);
			dline(x, my + 1, x + 5, my + 1, C_BLACK);
			dline(x + 4, my - 2, x + 6, my, C_BLACK);
			dline(x + 4, my + 2, x + 6, my, C_BLACK);
		}
		return 8;
	}
	if (strcmp(cmd, "\\Leftarrow") == 0) {
		if (draw) {
			int my = y + h / 2;
			dline(x + 1, my - 1, x + 6, my - 1, C_BLACK);
			dline(x + 1, my + 1, x + 6, my + 1, C_BLACK);
			dline(x + 2, my - 2, x, my, C_BLACK);
			dline(x + 2, my + 2, x, my, C_BLACK);
		}
		return 8;
	}
	if (strcmp(cmd, "\\Leftrightarrow") == 0 || strcmp(cmd, "\\iff") == 0) {
		if (draw) {
			int my = y + h / 2;
			dline(x + 1, my - 1, x + 6, my - 1, C_BLACK);
			dline(x + 1, my + 1, x + 6, my + 1, C_BLACK);
			dline(x + 2, my - 2, x, my, C_BLACK);
			dline(x + 2, my + 2, x, my, C_BLACK);
			dline(x + 5, my - 2, x + 7, my, C_BLACK);
			dline(x + 5, my + 2, x + 7, my, C_BLACK);
		}
		return 9;
	}
	return 0;
}

static const char *match_latex_sym(const char *p, int *advance, int *is_vec, char *vec_cmd)
{
	static const char *const vecs[] = {
		/* Operadores grandes (más largos primero) */
		"\\iiint", "\\iint", "\\oint", "\\int", "\\sum", "\\prod",
		/* Griegas minúsculas y mayúsculas */
		"\\varepsilon", "\\epsilon", "\\vartheta", "\\varphi",
		"\\lambda", "\\alpha", "\\gamma", "\\delta", "\\theta",
		"\\sigma", "\\omega", "\\beta", "\\chi", "\\eta", "\\rho",
		"\\tau", "\\phi", "\\psi", "\\mu", "\\pi",
		"\\Lambda", "\\Delta", "\\Sigma", "\\Omega", "\\Gamma",
		"\\Theta", "\\Phi", "\\Psi", "\\Pi",
		/* Cálculo, lógica, conjuntos, relaciones, flechas */
		"\\leftrightarrow", "\\Leftrightarrow", "\\rightarrow", "\\Rightarrow",
		"\\leftarrow", "\\Leftarrow", "\\downarrow", "\\uparrow",
		"\\subseteq", "\\emptyset", "\\varnothing", "\\implies",
		"\\partial", "\\approx", "\\propto", "\\forall", "\\exists",
		"\\subset", "\\notin", "\\equiv", "\\infty", "\\nabla",
		"\\oplus", "\\otimes", "\\times", "\\angle", "\\degree",
		"\\mapsto", "\\hbar", "\\cdot", "\\perp", "\\circ",
		"\\leq", "\\geq", "\\neq", "\\cup", "\\cap", "\\div",
		"\\iff", "\\pm", "\\mp", "\\le", "\\ge", "\\ne", "\\in",
		"\\to", "\\gets",
		NULL
	};
	for (int i = 0; vecs[i]; i++) {
		size_t len = strlen(vecs[i]);
		if (strncmp(p, vecs[i], len) == 0 && !isalpha((unsigned char)p[len])) {
			*advance = (int)len;
			*is_vec = 1;
			strncpy(vec_cmd, vecs[i], 23);
			vec_cmd[23] = '\0';
			return "";
		}
	}
	*is_vec = 0;

	/* Escapes de un carácter */
	if (p[0] == '\\') {
		char c1 = p[1];
		if (c1 == ',' || c1 == ';' || c1 == ':' || c1 == ' ') { *advance = 2; return " "; }
		if (c1 == '!') { *advance = 2; return ""; }
		if (c1 == '{') { *advance = 2; return "{"; }
		if (c1 == '}') { *advance = 2; return "}"; }
		if (c1 == '|') { *advance = 2; return "||"; }
		if (c1 == '%') { *advance = 2; return "%"; }
		if (c1 == '$') { *advance = 2; return "$"; }
		if (c1 == '&') { *advance = 2; return "&"; }
		if (c1 == '_') { *advance = 2; return "_"; }
	}

	static const struct { const char *cmd; const char *out; } map[] = {
		/* Funciones trigonométricas e hiperbólicas */
		{"\\arcsin", "arcsin"}, {"\\arccos", "arccos"}, {"\\arctan", "arctan"},
		{"\\sinh", "sinh"}, {"\\cosh", "cosh"}, {"\\tanh", "tanh"}, {"\\coth", "coth"},
		{"\\sin", "sin"}, {"\\cos", "cos"}, {"\\tan", "tan"},
		{"\\cot", "cot"}, {"\\sec", "sec"}, {"\\csc", "csc"},
		/* Logaritmos, exponenciales y operadores estándar */
		{"\\limsup", "limsup"}, {"\\liminf", "liminf"},
		{"\\exp", "exp"}, {"\\log", "log"}, {"\\ln", "ln"}, {"\\lg", "lg"},
		{"\\max", "max"}, {"\\min", "min"}, {"\\sup", "sup"}, {"\\inf", "inf"},
		{"\\arg", "arg"}, {"\\det", "det"}, {"\\dim", "dim"}, {"\\gcd", "gcd"},
		{"\\deg", "deg"}, {"\\ker", "ker"}, {"\\hom", "hom"},
		{"\\Pr", "Pr"}, {"\\Re", "Re"}, {"\\Im", "Im"},
		{"\\pmod", " mod "}, {"\\bmod", " mod "}, {"\\mod", " mod "},
		/* Relaciones, lógica y símbolos varios */
		{"\\simeq", "~="}, {"\\cong", "~="}, {"\\sim", "~"},
		{"\\gg", ">>"}, {"\\ll", "<<"},
		{"\\supset", ">"}, {"\\supseteq", ">="},
		{"\\parallel", "||"}, {"\\mid", "|"},
		{"\\land", "^"}, {"\\wedge", "^"}, {"\\lor", "v"}, {"\\vee", "v"},
		{"\\lnot", "~"}, {"\\neg", "~"},
		{"\\langle", "<"}, {"\\rangle", ">"},
		{"\\lfloor", "["}, {"\\rfloor", "]"}, {"\\lceil", "["}, {"\\rceil", "]"},
		{"\\cdots", "..."}, {"\\ldots", "..."}, {"\\dots", "..."},
		{"\\vdots", ":"}, {"\\ddots", "..."},
		{"\\prime", "'"}, {"\\ast", "*"}, {"\\star", "*"}, {"\\bullet", "*"},
		/* Griegas restantes */
		{"\\kappa", "k"}, {"\\zeta", "z"}, {"\\nu", "v"}, {"\\xi", "x"}, {"\\ell", "l"},
		{"\\Xi", "Xi"}, {"\\Upsilon", "Y"},
		/* Espaciado y modificadores de tamaño/estilo ignorados */
		{"\\qquad", "  "}, {"\\quad", " "}, {"\\enspace", " "}, {"\\thinspace", " "},
		{"\\displaystyle", ""}, {"\\textstyle", ""}, {"\\scriptstyle", ""}, {"\\scriptscriptstyle", ""},
		{"\\left", ""}, {"\\right", ""},
		{"\\Biggl", ""}, {"\\Biggr", ""}, {"\\biggl", ""}, {"\\biggr", ""},
		{"\\Bigl", ""}, {"\\Bigr", ""}, {"\\bigl", ""}, {"\\bigr", ""},
		{"\\Bigg", ""}, {"\\bigg", ""}, {"\\Big", ""}, {"\\big", ""},
		{NULL, NULL}
	};
	for (int i = 0; map[i].cmd; i++) {
		size_t len = strlen(map[i].cmd);
		if (strncmp(p, map[i].cmd, len) == 0 && !isalpha((unsigned char)p[len])) {
			*advance = (int)len;
			return map[i].out;
		}
	}
	return NULL;
}

static int extract_braces(const char *p, char *out, int max_out)
{
	if (*p != '{') return 0;
	int depth = 0, i = 0, o = 0;
	while (p[i]) {
		if (p[i] == '{') {
			if (depth > 0 && o < max_out - 1) out[o++] = '{';
			depth++;
		} else if (p[i] == '}') {
			depth--;
			if (depth == 0) {
				out[o] = '\0';
				return i + 1;
			}
			if (o < max_out - 1) out[o++] = '}';
		} else if (depth > 0 && o < max_out - 1) {
			out[o++] = p[i];
		}
		i++;
	}
	out[o] = '\0';
	return i;
}

static int extract_brackets(const char *p, char *out, int max_out)
{
	if (*p != '[') return 0;
	int i = 1, o = 0;
	while (p[i] && p[i] != ']') {
		if (o < max_out - 1) out[o++] = p[i];
		i++;
	}
	out[o] = '\0';
	return (p[i] == ']') ? i + 1 : i;
}

/* Lee un argumento LaTeX: {grupo}, \comando, o un carácter simple */
static int read_math_arg(const char *p, char *out, int max_out)
{
	const char *s = p;
	while (*s == ' ') s++;
	int skip = (int)(s - p);
	if (*s == '{') {
		return skip + extract_braces(s, out, max_out);
	}
	if (*s == '\\') {
		int i = 1;
		if (isalpha((unsigned char)s[1])) {
			while (isalpha((unsigned char)s[i])) i++;
		} else if (s[1]) {
			i = 2;
		}
		int len = i < max_out - 1 ? i : max_out - 1;
		memcpy(out, s, len);
		out[len] = '\0';
		return skip + i;
	}
	if (*s) {
		if (max_out > 1) { out[0] = *s; out[1] = '\0'; }
		return skip + 1;
	}
	out[0] = '\0';
	return skip;
}

/* Comprueba si p empieza con un comando de texto/fuente con argumento {...} */
static int match_wrapper_cmd(const char *p, int *is_plain_text)
{
	static const struct { const char *cmd; int plain; } wrappers[] = {
		{"\\operatorname", 1}, {"\\text", 1}, {"\\mbox", 1},
		{"\\mathrm", 1}, {"\\mathsf", 1}, {"\\mathtt", 1},
		{"\\mathbf", 0}, {"\\mathit", 0}, {"\\mathcal", 0},
		{"\\mathbb", 0}, {"\\mathfrak", 0}, {"\\boldsymbol", 0}, {"\\bm", 0},
		{NULL, 0}
	};
	for (int i = 0; wrappers[i].cmd; i++) {
		size_t len = strlen(wrappers[i].cmd);
		if (strncmp(p, wrappers[i].cmd, len) == 0 && p[len] == '{') {
			*is_plain_text = wrappers[i].plain;
			return (int)len;
		}
	}
	return 0;
}

/* Comprueba si p empieza con un acento matemático (\vec, \hat, \bar, \tilde, \dot, \ddot, etc.) */
static int match_accent_cmd(const char *p, int *kind)
{
	static const struct { const char *cmd; int kind; } accents[] = {
		{"\\overline", 3}, {"\\underline", 4},
		{"\\widehat", 2}, {"\\widetilde", 1},
		{"\\tilde", 1}, {"\\vec", 0}, {"\\hat", 2},
		{"\\bar", 3}, {"\\ddot", 6}, {"\\dot", 5},
		{NULL, 0}
	};
	for (int i = 0; accents[i].cmd; i++) {
		size_t len = strlen(accents[i].cmd);
		if (strncmp(p, accents[i].cmd, len) == 0 && p[len] == '{') {
			*kind = accents[i].kind;
			return (int)len;
		}
	}
	return 0;
}

static int draw_math_expr(int x, int y, const char *expr, int draw, math_metrics_t *out, int depth);

/* Renderiza entornos \begin{pmatrix|bmatrix|vmatrix|Bmatrix|matrix|cases|aligned}... */
static int draw_math_env(int x, int y, const char *p, int draw, math_metrics_t *out, int depth)
{
	char env_name[24];
	int n_env = extract_braces(p + 6, env_name, sizeof(env_name));
	if (n_env == 0) return 0;

	char end_tag[36];
	snprintf(end_tag, sizeof(end_tag), "\\end{%s}", env_name);
	const char *body_start = p + 6 + n_env;
	const char *body_end = strstr(body_start, end_tag);
	if (!body_end) return 0;

	char ldelim = 0, rdelim = 0;
	int is_cases = 0;
	if (strcmp(env_name, "pmatrix") == 0)      { ldelim = '('; rdelim = ')'; }
	else if (strcmp(env_name, "bmatrix") == 0) { ldelim = '['; rdelim = ']'; }
	else if (strcmp(env_name, "vmatrix") == 0) { ldelim = '|'; rdelim = '|'; }
	else if (strcmp(env_name, "Bmatrix") == 0) { ldelim = '{'; rdelim = '}'; }
	else if (strcmp(env_name, "cases") == 0)   { ldelim = '{'; rdelim = 0; is_cases = 1; }

	/* Divide en filas (por \\) y columnas (por &), máx 5x4 */
	char cells[5][4][64];
	int col_w[4] = {0, 0, 0, 0};
	int row_above[5] = {0, 0, 0, 0, 0};
	int row_below[5] = {8, 8, 8, 8, 8};
	int nrows = 0, max_cols = 0;

	const char *s = body_start;
	while (s < body_end && nrows < 5) {
		/* Busca fin de fila (\\) o body_end */
		const char *row_end = body_end;
		int bdepth = 0;
		for (const char *q = s; q < body_end; q++) {
			if (*q == '{') bdepth++;
			else if (*q == '}' && bdepth > 0) bdepth--;
			else if (bdepth == 0 && q[0] == '\\' && q + 1 < body_end && q[1] == '\\') {
				row_end = q;
				break;
			}
		}

		/* Divide fila en columnas por & */
		int c = 0;
		const char *cs = s;
		while (cs <= row_end && c < 4) {
			const char *ce = row_end;
			bdepth = 0;
			for (const char *q = cs; q < row_end; q++) {
				if (*q == '{') bdepth++;
				else if (*q == '}' && bdepth > 0) bdepth--;
				else if (bdepth == 0 && *q == '&') {
					ce = q;
					break;
				}
			}
			while (cs < ce && (*cs == ' ' || *cs == '\n' || *cs == '\r' || *cs == '\t')) cs++;
			const char *ce_trim = ce;
			while (ce_trim > cs && (ce_trim[-1] == ' ' || ce_trim[-1] == '\n' || ce_trim[-1] == '\r' || ce_trim[-1] == '\t')) ce_trim--;

			int len = (int)(ce_trim - cs);
			if (len >= 63) len = 63;
			memcpy(cells[nrows][c], cs, len);
			cells[nrows][c][len] = '\0';

			math_metrics_t cm;
			draw_math_expr(0, 0, cells[nrows][c], 0, &cm, depth + 1);
			if (cm.w > col_w[c]) col_w[c] = cm.w;
			if (cm.above > row_above[nrows]) row_above[nrows] = cm.above;
			if (cm.below > row_below[nrows]) row_below[nrows] = cm.below;
			c++;
			if (ce == row_end) break;
			cs = ce + 1;
		}
		for (int k = c; k < 4; k++) cells[nrows][k][0] = '\0';
		if (c > max_cols) max_cols = c;
		nrows++;

		if (row_end < body_end) s = row_end + 2;
		else break;
		/* Saltar espacios finales tras \\ */
		const char *chk = s;
		while (chk < body_end && (*chk == ' ' || *chk == '\n' || *chk == '\r' || *chk == '\t')) chk++;
		if (chk >= body_end) break;
	}

	int col_gap = is_cases ? 8 : 6;
	int row_gap = 2;
	int total_h = 0;
	for (int r = 0; r < nrows; r++) {
		total_h += row_above[r] + row_below[r];
		if (r + 1 < nrows) total_h += row_gap;
	}
	int top_y = y + 4 - total_h / 2;
	int bot_y = top_y + total_h - 1;

	int cur_x = x;
	if (ldelim) cur_x += draw_tall_delim(cur_x, top_y, bot_y, ldelim, draw) + 1;

	int ry = top_y;
	for (int r = 0; r < nrows; r++) {
		int base_y = ry + row_above[r];
		int cx = cur_x;
		for (int c = 0; c < max_cols; c++) {
			if (cells[r][c][0]) {
				math_metrics_t cm;
				draw_math_expr(0, 0, cells[r][c], 0, &cm, depth + 1);
				int ox = is_cases ? cx : cx + (col_w[c] - cm.w) / 2;
				if (draw) draw_math_expr(ox, base_y, cells[r][c], 1, NULL, depth + 1);
			}
			cx += col_w[c];
			if (c + 1 < max_cols) cx += col_gap;
		}
		ry += row_above[r] + row_below[r] + row_gap;
	}

	int content_w = 0;
	for (int c = 0; c < max_cols; c++) {
		content_w += col_w[c];
		if (c + 1 < max_cols) content_w += col_gap;
	}
	cur_x += content_w;
	if (rdelim) cur_x += 1 + draw_tall_delim(cur_x + 1, top_y, bot_y, rdelim, draw);

	if (out) {
		out->w = cur_x - x;
		out->above = (y - top_y > 0) ? (y - top_y) : 0;
		out->below = (bot_y - y + 1 > 8) ? (bot_y - y + 1) : 8;
	}
	return (int)((body_end + strlen(end_tag)) - p);
}

static void merge_metrics(math_metrics_t *acc, int above, int below)
{
	if (above > acc->above) acc->above = above;
	if (below > acc->below) acc->below = below;
}

static int draw_math_expr(int x, int y, const char *expr, int draw, math_metrics_t *out, int depth)
{
	math_metrics_t m = {0, 0, 8};
	if (depth >= MAX_MATH_DEPTH) {
		if (out) *out = m;
		return 0;
	}

	int cur_x = x;
	const char *p = expr;
	while (*p) {
		/* Entornos \begin{...}...\end{...} */
		if (strncmp(p, "\\begin{", 7) == 0) {
			math_metrics_t em = {0, 0, 8};
			int adv = draw_math_env(cur_x, y, p, draw, &em, depth);
			if (adv > 0) {
				cur_x += em.w;
				merge_metrics(&m, em.above, em.below);
				p += adv;
				continue;
			}
		}

		/* Fracciones: \frac, \dfrac, \tfrac */
		if ((strncmp(p, "\\frac", 5) == 0 && !isalpha((unsigned char)p[5])) ||
		    (strncmp(p, "\\dfrac", 6) == 0 && !isalpha((unsigned char)p[6])) ||
		    (strncmp(p, "\\tfrac", 6) == 0 && !isalpha((unsigned char)p[6]))) {
			int cmd_len = (p[1] == 'f') ? 5 : 6;
			char num[128], den[128];
			int n1 = read_math_arg(p + cmd_len, num, sizeof(num));
			int n2 = read_math_arg(p + cmd_len + n1, den, sizeof(den));
			math_metrics_t mn, md;
			draw_math_expr(0, 0, num, 0, &mn, depth + 1);
			draw_math_expr(0, 0, den, 0, &md, depth + 1);
			int w = (mn.w > md.w ? mn.w : md.w) + 4;
			int bar_y = y + 3;
			int num_y = bar_y - 1 - mn.below;
			int den_y = bar_y + 2 + md.above;
			if (draw) {
				draw_math_expr(cur_x + (w - mn.w) / 2, num_y, num, 1, NULL, depth + 1);
				dline(cur_x, bar_y, cur_x + w - 2, bar_y, C_BLACK);
				draw_math_expr(cur_x + (w - md.w) / 2, den_y, den, 1, NULL, depth + 1);
			}
			int frac_above = y - (num_y - mn.above);
			int frac_below = (den_y + md.below) - y;
			merge_metrics(&m, frac_above, frac_below);
			cur_x += w;
			p += cmd_len + n1 + n2;
			continue;
		}

		/* Coeficiente binomial: \binom, \dbinom, \tbinom */
		if ((strncmp(p, "\\binom", 6) == 0 && !isalpha((unsigned char)p[6])) ||
		    (strncmp(p, "\\dbinom", 7) == 0 && !isalpha((unsigned char)p[7])) ||
		    (strncmp(p, "\\tbinom", 7) == 0 && !isalpha((unsigned char)p[7]))) {
			int cmd_len = (p[1] == 'b') ? 6 : 7;
			char top[64], bot[64];
			int n1 = read_math_arg(p + cmd_len, top, sizeof(top));
			int n2 = read_math_arg(p + cmd_len + n1, bot, sizeof(bot));
			math_metrics_t mt, mb;
			draw_math_expr(0, 0, top, 0, &mt, depth + 1);
			draw_math_expr(0, 0, bot, 0, &mb, depth + 1);
			int inner_w = (mt.w > mb.w ? mt.w : mb.w) + 2;
			int top_y = y + 2 - mt.below;
			int bot_y = y + 4 + mb.above;
			int y_top = top_y - mt.above;
			int y_bot = bot_y + mb.below - 1;

			int lw = draw_tall_delim(cur_x, y_top, y_bot, '(', draw);
			if (draw) {
				draw_math_expr(cur_x + lw + (inner_w - mt.w) / 2, top_y, top, 1, NULL, depth + 1);
				draw_math_expr(cur_x + lw + (inner_w - mb.w) / 2, bot_y, bot, 1, NULL, depth + 1);
			}
			int rw = draw_tall_delim(cur_x + lw + inner_w, y_top, y_bot, ')', draw);
			merge_metrics(&m, y - y_top, y_bot - y + 1);
			cur_x += lw + inner_w + rw;
			p += cmd_len + n1 + n2;
			continue;
		}

		/* Raíces: \sqrt{expr} y \sqrt[n]{expr} */
		if (strncmp(p, "\\sqrt", 5) == 0 && (p[5] == '{' || p[5] == '[')) {
			char root_idx[16] = "";
			int adv_idx = 0;
			if (p[5] == '[') adv_idx = extract_brackets(p + 5, root_idx, sizeof(root_idx));
			char inner[128];
			int n1 = read_math_arg(p + 5 + adv_idx, inner, sizeof(inner));
			math_metrics_t mi, mr = {0, 0, 8};
			draw_math_expr(0, 0, inner, 0, &mi, depth + 1);
			int idx_w = 0;
			if (root_idx[0]) {
				draw_math_expr(0, 0, root_idx, 0, &mr, depth + 1);
				idx_w = mr.w;
			}
			int top_bar = y - mi.above - 2;
			int bot_rad = y + mi.below - 1;
			if (draw) {
				if (root_idx[0]) {
					draw_math_expr(cur_x, top_bar - 1, root_idx, 1, NULL, depth + 1);
				}
				int rx = cur_x + idx_w;
				dline(rx, y + 4, rx + 2, bot_rad, C_BLACK);
				dline(rx + 2, bot_rad, rx + 4, top_bar, C_BLACK);
				dline(rx + 4, top_bar, rx + 5 + mi.w, top_bar, C_BLACK);
				draw_math_expr(rx + 5, y, inner, 1, NULL, depth + 1);
			}
			int rad_above = y - top_bar + (root_idx[0] ? 1 : 0);
			merge_metrics(&m, rad_above, mi.below);
			cur_x += idx_w + mi.w + 6;
			p += 5 + adv_idx + n1;
			continue;
		}

		/* Límite con subíndice apilado: \lim_{...} */
		if (strncmp(p, "\\lim", 4) == 0 && !isalpha((unsigned char)p[4])) {
			p += 4;
			char low[48] = "";
			if (*p == '_') p += 1 + read_math_arg(p + 1, low, sizeof(low));
			int ws = 3 * CHAR_W;
			math_metrics_t ml = {0, 0, 8};
			if (low[0]) draw_math_expr(0, 0, low, 0, &ml, depth + 1);
			int w = (ml.w > ws) ? ml.w : ws;
			if (draw) {
				dprint(cur_x + (w - ws) / 2, y, C_BLACK, "lim");
				if (low[0]) draw_math_expr(cur_x + (w - ml.w) / 2, y + 9 + ml.above, low, 1, NULL, depth + 1);
			}
			if (low[0]) merge_metrics(&m, 0, 9 + ml.above + ml.below);
			cur_x += w + 2;
			continue;
		}

		/* Comandos de texto / fuente: \text{}, \mathrm{}, \mathbf{}, \mathbb{}, etc. */
		int is_plain = 0;
		int wlen = match_wrapper_cmd(p, &is_plain);
		if (wlen > 0) {
			char txt[96];
			int n1 = extract_braces(p + wlen, txt, sizeof(txt));
			if (is_plain) {
				if (draw) dprint(cur_x, y, C_BLACK, "%s", txt);
				cur_x += (int)strlen(txt) * CHAR_W;
			} else {
				math_metrics_t tm;
				draw_math_expr(cur_x, y, txt, draw, &tm, depth + 1);
				cur_x += tm.w;
				merge_metrics(&m, tm.above, tm.below);
			}
			p += wlen + n1;
			continue;
		}

		/* Acentos y decoraciones: \vec, \tilde, \hat, \bar, \overline, \underline, \dot, \ddot */
		int acc_kind = -1;
		int alen = match_accent_cmd(p, &acc_kind);
		if (alen > 0) {
			char inner[48];
			int n1 = extract_braces(p + alen, inner, sizeof(inner));
			math_metrics_t mi;
			draw_math_expr(cur_x, y, inner, draw, &mi, depth + 1);
			int ay = y - mi.above - 2;
			if (draw && mi.w > 0) {
				int cx = cur_x + mi.w / 2;
				if (acc_kind == 0) { /* \vec */
					dline(cur_x, ay, cur_x + mi.w - 1, ay, C_BLACK);
					dpixel(cur_x + mi.w - 2, ay - 1, C_BLACK);
					dpixel(cur_x + mi.w - 2, ay + 1, C_BLACK);
				} else if (acc_kind == 1) { /* \tilde */
					for (int k = 0; k < mi.w; k++) {
						int dy = ((k * 4) / (mi.w > 1 ? mi.w : 1)) % 4;
						int py = (dy == 1) ? ay - 1 : (dy == 3) ? ay + 1 : ay;
						dpixel(cur_x + k, py, C_BLACK);
					}
				} else if (acc_kind == 2) { /* \hat */
					dline(cur_x, ay + 1, cx, ay - 1, C_BLACK);
					dline(cx, ay - 1, cur_x + mi.w - 1, ay + 1, C_BLACK);
				} else if (acc_kind == 3) { /* \bar / \overline */
					dline(cur_x, ay, cur_x + mi.w - 1, ay, C_BLACK);
				} else if (acc_kind == 4) { /* \underline */
					dline(cur_x, y + mi.below, cur_x + mi.w - 1, y + mi.below, C_BLACK);
				} else if (acc_kind == 5) { /* \dot */
					dpixel(cx, ay, C_BLACK);
					dpixel(cx + 1, ay, C_BLACK);
				} else if (acc_kind == 6) { /* \ddot */
					dpixel(cx - 1, ay, C_BLACK);
					dpixel(cx + 2, ay, C_BLACK);
				}
			}
			if (acc_kind == 4) merge_metrics(&m, mi.above, mi.below + 2);
			else merge_metrics(&m, mi.above + 3, mi.below);
			cur_x += mi.w;
			p += alen + n1;
			continue;
		}

		/* Subíndices y superíndices (con apilado simultáneo si ambos aparecen juntos) */
		if (*p == '^' || *p == '_') {
			char sup[48] = "", sub[48] = "";
			int has_sup = 0, has_sub = 0;
			for (int k = 0; k < 2; k++) {
				if (*p == '^' && !has_sup) {
					has_sup = 1;
					p += 1 + read_math_arg(p + 1, sup, sizeof(sup));
				} else if (*p == '_' && !has_sub) {
					has_sub = 1;
					p += 1 + read_math_arg(p + 1, sub, sizeof(sub));
				}
			}
			int dy_off = (has_sup && has_sub) ? 4 : 3;
			int w_used = 0;
			if (has_sup) {
				math_metrics_t ms;
				draw_math_expr(cur_x, y - dy_off, sup, draw, &ms, depth + 1);
				if (ms.w > w_used) w_used = ms.w;
				merge_metrics(&m, ms.above + dy_off, ms.below - dy_off);
			}
			if (has_sub) {
				math_metrics_t mb;
				draw_math_expr(cur_x, y + dy_off, sub, draw, &mb, depth + 1);
				if (mb.w > w_used) w_used = mb.w;
				merge_metrics(&m, mb.above - dy_off, mb.below + dy_off);
			}
			cur_x += w_used;
			continue;
		}

		/* Comandos y símbolos LaTeX */
		if (*p == '\\') {
			int adv = 0, is_vec = 0;
			char vec_cmd[24];
			const char *sym = match_latex_sym(p, &adv, &is_vec, vec_cmd);

			if (is_vec && (strcmp(vec_cmd, "\\sum") == 0 || strcmp(vec_cmd, "\\prod") == 0)) {
				p += adv;
				char low[48] = "", up[48] = "";
				for (int k = 0; k < 2; k++) {
					if (*p == '_') p += 1 + read_math_arg(p + 1, low, sizeof(low));
					else if (*p == '^') p += 1 + read_math_arg(p + 1, up, sizeof(up));
				}
				int ws = draw_vector_sym(0, 0, 10, vec_cmd, 0);
				math_metrics_t ml = {0, 0, 8}, mu = {0, 0, 8};
				if (low[0]) draw_math_expr(0, 0, low, 0, &ml, depth + 1);
				if (up[0])  draw_math_expr(0, 0, up, 0, &mu, depth + 1);
				int w = ws;
				if (ml.w > w) w = ml.w;
				if (mu.w > w) w = mu.w;
				int sym_y = y - 1;
				if (draw) {
					if (up[0])  draw_math_expr(cur_x + (w - mu.w) / 2, sym_y - 1 - mu.below, up, 1, NULL, depth + 1);
					draw_vector_sym(cur_x + (w - ws) / 2, sym_y, 10, vec_cmd, 1);
					if (low[0]) draw_math_expr(cur_x + (w - ml.w) / 2, sym_y + 11 + ml.above, low, 1, NULL, depth + 1);
				}
				int op_above = up[0] ? (1 + mu.below + mu.above + 1) : 1;
				int op_below = low[0] ? (10 + ml.above + ml.below) : 9;
				merge_metrics(&m, op_above, op_below);
				cur_x += w + 2;
				continue;
			}
			if (is_vec && (strcmp(vec_cmd, "\\int") == 0 || strcmp(vec_cmd, "\\oint") == 0 ||
			               strcmp(vec_cmd, "\\iint") == 0 || strcmp(vec_cmd, "\\iiint") == 0)) {
				p += adv;
				char low[48] = "", up[48] = "";
				for (int k = 0; k < 2; k++) {
					if (*p == '_') p += 1 + read_math_arg(p + 1, low, sizeof(low));
					else if (*p == '^') p += 1 + read_math_arg(p + 1, up, sizeof(up));
				}
				int sym_h = 12;
				int sym_y = y - 2;
				int ws = draw_vector_sym(cur_x, sym_y, sym_h, vec_cmd, draw);
				int lim_w = 0;
				if (up[0]) {
					math_metrics_t mu;
					draw_math_expr(cur_x + ws - 1, sym_y - 2, up, draw, &mu, depth + 1);
					if (mu.w > lim_w) lim_w = mu.w;
					merge_metrics(&m, 4 + mu.above, 0);
				}
				if (low[0]) {
					math_metrics_t ml;
					draw_math_expr(cur_x + ws - 1, sym_y + sym_h - 4, low, draw, &ml, depth + 1);
					if (ml.w > lim_w) lim_w = ml.w;
					merge_metrics(&m, 0, sym_h - 6 + ml.below);
				}
				merge_metrics(&m, 2, 10);
				cur_x += ws + lim_w + 1;
				continue;
			}
			if (is_vec) {
				cur_x += draw_vector_sym(cur_x, y, 8, vec_cmd, draw);
				p += adv;
				continue;
			}
			if (sym) {
				int len = (int)strlen(sym);
				if (draw && len > 0) dprint(cur_x, y, C_BLACK, "%s", sym);
				cur_x += len * CHAR_W;
				p += adv;
				continue;
			}
			/* Comando desconocido: evita imprimir barra invertida si es alfabético */
			if (isalpha((unsigned char)p[1])) {
				p++;
				while (isalpha((unsigned char)*p)) {
					if (draw) dprint(cur_x, y, C_BLACK, "%c", *p);
					cur_x += CHAR_W;
					p++;
				}
			} else {
				if (draw) dprint(cur_x, y, C_BLACK, "%c", *p);
				cur_x += CHAR_W;
				p++;
			}
			continue;
		}

		if (*p == '{' || *p == '}') {
			p++;
			continue;
		}

		if (draw) dprint(cur_x, y, C_BLACK, "%c", *p);
		cur_x += CHAR_W;
		p++;
	}

	m.w = cur_x - x;
	if (out) *out = m;
	return m.w;
}

static int is_table_sep(const char *s)
{
	if (*s != '|') return 0;
	while (*s) {
		if (*s != '|' && *s != '-' && *s != ':' && *s != ' ') return 0;
		s++;
	}
	return 1;
}

/* Renderiza texto con soporte inline $...$, ajuste de línea a wrap_w y sin solapamientos */
static void render_inline(const char *s, int start_x, int *y_ptr, int wrap_w, int scroll_x, int draw)
{
	int x = start_x;
	int y = *y_ptr;
	int row_extra_top = 0;
	int row_extra_bot = 0;

	while (*s) {
		if (*s == '*' && s[1] == '*') { s += 2; continue; }
		if (*s == '*' || *s == '`') { s++; continue; }

		if (*s == '$') {
			const char *end = strchr(s + 1, '$');
			if (end) {
				char expr[256];
				int elen = (int)(end - (s + 1));
				if (elen >= (int)sizeof(expr)) elen = (int)sizeof(expr) - 1;
				memcpy(expr, s + 1, elen);
				expr[elen] = '\0';

				math_metrics_t mm;
				draw_math_expr(0, 0, expr, 0, &mm, 0);

				if (x > start_x && x + mm.w > wrap_w) {
					y += LINE_H + row_extra_bot;
					row_extra_top = 0;
					row_extra_bot = 0;
					x = start_x;
				}
				int need_top = (mm.above > 3) ? (mm.above - 3) : 0;
				if (need_top > row_extra_top) {
					y += (need_top - row_extra_top);
					row_extra_top = need_top;
				}
				int need_bot = (mm.below > 8) ? (mm.below - 8) : 0;
				if (need_bot > row_extra_bot) row_extra_bot = need_bot;

				if (draw && y + mm.below > -4 && y - mm.above < SCREEN_H + 4)
					draw_math_expr(x - scroll_x, y, expr, 1, NULL, 0);
				x += mm.w;
				s = end + 1;
				continue;
			}
		}

		/* Salto de línea por palabra completa */
		if (*s != ' ' && (x == start_x || s[-1] == ' ')) {
			int wlen = 0;
			while (s[wlen] && s[wlen] != ' ' && s[wlen] != '$' && s[wlen] != '*') wlen++;
			if (x > start_x && x + wlen * CHAR_W > wrap_w) {
				y += LINE_H + row_extra_bot;
				row_extra_top = 0;
				row_extra_bot = 0;
				x = start_x;
			}
		}
		if (x + CHAR_W > wrap_w) {
			y += LINE_H + row_extra_bot;
			row_extra_top = 0;
			row_extra_bot = 0;
			x = start_x;
		}
		if (draw && y > -10 && y < SCREEN_H)
			dprint(x - scroll_x, y, C_BLACK, "%c", *s);
		x += CHAR_W;
		s++;
	}
	*y_ptr = y + LINE_H + row_extra_bot;
}

/* Renderiza una fila de tabla Markdown con columnas equidistantes y bordes */
static void render_table_row(const char *trim, int *y_ptr, int wrap_w, int scroll_x, int draw)
{
	char cells[6][96];
	int ncols = 0;
	const char *p = trim;
	if (*p == '|') p++;
	while (*p && ncols < 6) {
		const char *bar = strchr(p, '|');
		if (!bar) break;
		const char *a = p, *b = bar;
		while (a < b && *a == ' ') a++;
		while (b > a && b[-1] == ' ') b--;
		int len = (int)(b - a);
		if (len >= 95) len = 95;
		memcpy(cells[ncols], a, len);
		cells[ncols][len] = '\0';
		ncols++;
		p = bar + 1;
	}
	if (ncols == 0) return;

	int col_w = wrap_w / ncols;
	if (col_w < 76) col_w = 76;
	int total_w = col_w * ncols;
	int y = *y_ptr;

	if (draw && y > -12 && y < SCREEN_H) {
		dline(2 - scroll_x, y, 2 + total_w - scroll_x, y, C_BLACK);
		for (int c = 0; c <= ncols; c++) {
			int bx = 2 + c * col_w - scroll_x;
			dline(bx, y, bx, y + 11, C_BLACK);
		}
		for (int c = 0; c < ncols; c++) {
			int cx = 4 + c * col_w;
			int cy = y + 2;
			render_inline(cells[c], cx, &cy, cx + col_w - 4, scroll_x, 1);
		}
		dline(2 - scroll_x, y + 11, 2 + total_w - scroll_x, y + 11, C_BLACK);
	}
	*y_ptr = y + 11;
}

static void render_display_math(const char *expr, int *y_ptr, int wrap_w, int scroll_x, int draw)
{
	math_metrics_t mm;
	draw_math_expr(0, 0, expr, 0, &mm, 0);
	int mx = (wrap_w - mm.w) / 2;
	if (mx < 2) mx = 2;
	int base_y = *y_ptr + mm.above + 2;
	if (draw && base_y + mm.below > -4 && base_y - mm.above < SCREEN_H + 4)
		draw_math_expr(mx - scroll_x, base_y, expr, 1, NULL, 0);
	*y_ptr = base_y + mm.below + 4;
}

static int render_document(int scroll_x, int scroll_y, int wrap_w, int draw)
{
	int y = 2 - scroll_y;
	const char *p = doc_buf;

	while (*p) {
		const char *eol = strchr(p, '\n');
		int len = eol ? (int)(eol - p) : (int)strlen(p);
		if (len > 0 && p[len - 1] == '\r') len--;

		char line[512];
		if (len >= (int)sizeof(line)) len = (int)sizeof(line) - 1;
		memcpy(line, p, len);
		line[len] = '\0';

		const char *trim = line;
		while (*trim == ' ' || *trim == '\t') trim++;

		if (*trim == '\0') {
			y += 5;
		} else if (strncmp(trim, "---", 3) == 0 && (trim[3] == '\0' || trim[3] == '-')) {
			if (draw && y >= 0 && y < SCREEN_H)
				dline(2 - scroll_x, y + 3, wrap_w - scroll_x, y + 3, C_BLACK);
			y += 7;
		} else if (is_table_sep(trim)) {
			/* Separador de tabla omitido porque las filas ya dibujan bordes */
		} else if (trim[0] == '|') {
			render_table_row(trim, &y, wrap_w, scroll_x, draw);
		} else if (trim[0] == '#') {
			int lvl = 0;
			while (trim[lvl] == '#') lvl++;
			const char *txt = trim + lvl;
			while (*txt == ' ') txt++;
			int y0 = y;
			render_inline(txt, 2, &y, wrap_w, scroll_x, draw);
			if (draw && y > 0 && y < SCREEN_H + 10) {
				if (lvl == 1) {
					dline(2 - scroll_x, y0 - 1, wrap_w - scroll_x, y0 - 1, C_BLACK);
					dline(2 - scroll_x, y - 1, wrap_w - scroll_x, y - 1, C_BLACK);
				} else {
					dline(2 - scroll_x, y - 2, wrap_w - scroll_x, y - 2, C_BLACK);
				}
			}
			y += 3;
		} else if (strncmp(trim, "$$", 2) == 0) {
			char expr[512];
			int tlen = (int)strlen(trim);
			if (tlen >= 4 && trim[tlen - 2] == '$' && trim[tlen - 1] == '$') {
				/* Bloque matemático en una sola línea: $$...$$ */
				int elen = tlen - 4;
				if (elen >= (int)sizeof(expr)) elen = (int)sizeof(expr) - 1;
				memcpy(expr, trim + 2, elen);
				expr[elen] = '\0';
				render_display_math(expr, &y, wrap_w, scroll_x, draw);
			} else {
				/* Bloque matemático multilínea: $$\n...\n$$ */
				int elen = 0;
				if (tlen > 2) {
					int cpy = tlen - 2;
					if (cpy >= (int)sizeof(expr) - 1) cpy = (int)sizeof(expr) - 1;
					memcpy(expr, trim + 2, cpy);
					elen = cpy;
				}
				while (eol) {
					p = eol + 1;
					eol = strchr(p, '\n');
					int nlen = eol ? (int)(eol - p) : (int)strlen(p);
					if (nlen > 0 && p[nlen - 1] == '\r') nlen--;
					const char *nl = p;
					int nl_len = nlen;
					while (nl_len > 0 && (*nl == ' ' || *nl == '\t')) { nl++; nl_len--; }
					if (nl_len >= 2 && strncmp(nl, "$$", 2) == 0) break;
					if (elen > 0 && elen < (int)sizeof(expr) - 1) expr[elen++] = ' ';
					int cpy = nl_len;
					if (elen + cpy >= (int)sizeof(expr)) cpy = (int)sizeof(expr) - 1 - elen;
					if (cpy > 0) {
						memcpy(expr + elen, nl, cpy);
						elen += cpy;
					}
				}
				expr[elen] = '\0';
				render_display_math(expr, &y, wrap_w, scroll_x, draw);
			}
		} else {
			int start_x = 2;
			const char *s = trim;
			if (s[0] == '>' && s[1] == ' ') {
				if (draw && y > -10 && y < SCREEN_H)
					dline(2 - scroll_x, y, 2 - scroll_x, y + 8, C_BLACK);
				start_x = 6;
				s += 2;
			} else if ((s[0] == '-' || s[0] == '*') && s[1] == ' ') {
				if (draw && y > -10 && y < SCREEN_H)
					dprint(2 - scroll_x, y, C_BLACK, "*");
				start_x = 9;
				s += 2;
			}
			render_inline(s, start_x, &y, wrap_w, scroll_x, draw);
		}

		if (!eol) break;
		p = eol + 1;
	}
	return y + scroll_y;
}

static void view_document(void)
{
	int scroll_x = 0;
	int scroll_y = 0;
	int wrap_w = 124;
	int total_h = render_document(0, 0, wrap_w, 0);
	int max_scroll = total_h > SCREEN_H ? total_h - SCREEN_H : 0;

	while (1) {
		dclear(C_WHITE);
		render_document(scroll_x, scroll_y, wrap_w, 1);
		dupdate();

		key_event_t ev = getkey();
		if (ev.key == KEY_EXIT)  break;
		if (ev.key == KEY_UP)    scroll_y -= 10;
		if (ev.key == KEY_DOWN)  scroll_y += 10;
		if (ev.key == KEY_LEFT)  scroll_x -= 12;
		if (ev.key == KEY_RIGHT) scroll_x += 12;
		if (ev.key == KEY_F1)    scroll_y -= 48;
		if (ev.key == KEY_F2)    scroll_y += 48;
		if (ev.key == KEY_F3 && wrap_w > 124) {
			wrap_w -= 24;
			total_h = render_document(0, 0, wrap_w, 0);
			max_scroll = total_h > SCREEN_H ? total_h - SCREEN_H : 0;
		}
		if (ev.key == KEY_F4 && wrap_w < 360) {
			wrap_w += 24;
			total_h = render_document(0, 0, wrap_w, 0);
			max_scroll = total_h > SCREEN_H ? total_h - SCREEN_H : 0;
		}
		if (scroll_x < 0) scroll_x = 0;
		if (scroll_x > 300) scroll_x = 300;
		if (scroll_y < 0) scroll_y = 0;
		if (scroll_y > max_scroll) scroll_y = max_scroll;
	}
}

#ifndef MDMATHVIEW_HOST_TEST
int main(void)
{
	doc_buf = malloc(MAX_DOC_SIZE);
	scan_files();
	int sel = 0;

	while (1) {
		dclear(C_WHITE);
		drect(0, 0, 127, 9, C_BLACK);
		dprint(2, 1, C_WHITE, "MdMathView (%d arch)", file_count);

		int total_items = file_count + 1;
		for (int i = 0; i < total_items && i < 5; i++) {
			int idx = (sel / 5) * 5 + i;
			if (idx >= total_items) break;
			int y = 13 + i * 10;
			const char *name = (idx == file_count) ? "[Demo integrada]" : file_list[idx];
			if (idx == sel) {
				drect(0, y - 1, 127, y + 8, C_BLACK);
				dprint(2, y, C_WHITE, "> %s", name);
			} else {
				dprint(2, y, C_BLACK, "  %s", name);
			}
		}
		dupdate();

		key_event_t ev = getkey();
		if (ev.key == KEY_UP && sel > 0) sel--;
		if (ev.key == KEY_DOWN && sel < total_items - 1) sel++;
		if (ev.key == KEY_EXE) {
			if (sel == file_count) {
				load_demo();
				view_document();
			} else if (load_file(file_list[sel])) {
				view_document();
			}
		}
	}
	return 1;
}
#endif
