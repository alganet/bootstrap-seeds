/* SPDX-FileCopyrightText: 2026 Alexandre Gomes Gaigalas
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * ====================================================================
 * hex0-seed for riscv64 UEFI -- minimal hex pair -> binary translator
 * ====================================================================
 *
 * Role in the bootstrap chain:
 *   This is the *seed* binary that breaks the chicken-and-egg in the
 *   riscv64 UEFI build. It accepts hand-written hex pairs and emits
 *   raw bytes; everything past hex0.efi is built by feeding successively
 *   richer source forms back through the same hex0 parser, then through
 *   the binaries that hex0 produced. So the cycle is:
 *
 *     hex0-seed.efi  --(hand-written hex0)-> hex0.efi
 *     hex0.efi       --(richer hex0)-------> hex1.efi
 *     hex1.efi       --(hex1 syntax)-------> hex2.efi
 *     hex2.efi       --(hex2 syntax)-------> M0.efi, catm.efi, ...
 *
 *   The seed is the ONLY pre-compiled binary in the chain (built from
 *   this file once via gcc, then locked at a known SHA-256). Every
 *   downstream binary is reproducible from sources after this point.
 *
 * Input format (hex0):
 *   - ASCII hex pairs (uppercase or lowercase, e.g. "4D5A").
 *   - Whitespace and newlines are skipped.
 *   - Lines starting with `#` are comments (skipped to end-of-line).
 *   - Two hex characters compose one output byte (high nibble first).
 *
 * Output: raw binary bytes, one per hex pair, written to argv[2].
 *
 * Why M2-Planet-compatible (and not just C99):
 *   The /matching/ riscv64 hex0.efi (built from this seed's output)
 *   must compile through M2-Planet later in the chain. Keeping the
 *   seed source within the M2-Planet C subset (no enums, no
 *   bitwise-and, no multi-arg conditions) means the hex0.hex0 file
 *   in this directory and this hex0-seed.c can stay structurally
 *   isomorphic -- which is why both files use `*` instead of `&&`
 *   for combined conditions, etc.
 *
 *   Drift caveat: the comment-purge loop here exits on c == 10, 13, OR
 *   EOF, while the .hex0 sibling's :purge_comment only exits on LF (10).
 *   Net effect on well-formed CRLF input is identical because the
 *   .hex0 simply keeps consuming past CR until LF terminates, but the
 *   two are not character-by-character isomorphic on this point. Treat
 *   the .hex0 as the trusted artifact; this .c is documentation.
 */

#include <stdio.h>
#include <stdlib.h>

int main(int argc, char** argv)
{
	FILE* fin;
	FILE* fout;
	int toggle;  /* -1 = waiting for first nibble, 0 = first nibble in `high` */
	int high;    /* high nibble accumulated when toggle == 0 */
	int c;
	int v;       /* numeric value of the current hex character */

	/* === Argument validation ===================================== */
	if(argc < 3) { fputs("ARGC<3\n", stdout); return 1; }
	fin = fopen(argv[1], "rb");
	if(fin == NULL) { fputs("E:fin\n", stdout); return 1; }
	fout = fopen(argv[2], "wb");
	if(fout == NULL) { fputs("E:fout\n", stdout); return 1; }

	/* === Main parse loop ========================================= */
	toggle = -1;
	high = 0;
	c = fgetc(fin);
	while(c != EOF)
	{
		if(c == 35)    /* '#' starts a comment */
		{
			c = fgetc(fin);
			while((c != 10) * (c != 13) * (c != EOF)) { c = fgetc(fin); }
			c = fgetc(fin);
		}
		/* hex digit classification: 0-9 / A-F / a-f
		 * `*` (multiply) replaces && to stay inside the M2-Planet C
		 * subset -- see file header. */
		else if((c >= 48) * (c < 58)) { v = c - 48; goto process; }   /* '0'-'9' */
		else if((c >= 65) * (c < 71)) { v = c - 55; goto process; }   /* 'A'-'F' */
		else if((c >= 97) * (c < 103)) { v = c - 87; goto process; }  /* 'a'-'f' */
		else { c = fgetc(fin); }
		/* Unreachable `if(1 == 0)` exists solely to host the `process:`
		 * label without giving it implicit fall-through reachability
		 * -- M2-Planet doesn't accept bare labels mid-loop. */
		if(1 == 0)
		{
process:
			if(toggle < 0) { high = v; toggle = 0; }       /* stash high nibble */
			else { fputc((high << 4) + v, fout); toggle = -1; }  /* emit byte */
			c = fgetc(fin);
		}
	}

	/* === Cleanup ================================================ */
	fclose(fin);
	fclose(fout);
	fputs("OK\n", stdout);
	return 0;
}
