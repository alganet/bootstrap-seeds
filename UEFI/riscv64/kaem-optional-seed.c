/* SPDX-FileCopyrightText: 2026 Alexandre Gomes Gaigalas
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * ====================================================================
 * kaem-optional-seed for riscv64 UEFI -- minimal kaem-script runner
 * ====================================================================
 *
 * Role in the bootstrap chain:
 *   The /seed/ kaem implementation that runs the very first build
 *   script (kaem.riscv64) inside the UEFI environment. It loads .efi
 *   binaries from the same FAT volume the seed lives on and chains
 *   them together with argv passed through ci->load_options.
 *
 *   A regular UEFI shell would do this, but several open-source EDK2
 *   builds for riscv64 either lack a usable shell or refuse to chain
 *   binaries with the layout we need. Hence: a hand-rolled kaem.
 *
 * Why "my_spawn" instead of EFI_SHELL_PROTOCOL or EFI's built-in
 * exec helpers:
 *   - We hold load_image / start_image / open_protocol directly,
 *     which works on bare EDK2 with no shell. EFI_SHELL is optional.
 *   - When we set ci->device = _image->device we bypass the
 *     LoadImage device_path resolver, which on riscv64 EDK2 has bugs
 *     where device_path lookups fail for sibling FAT entries even
 *     though the volume is open. Sharing our own image's device
 *     handle sidesteps the issue entirely.
 *
 * Script syntax (kaem.riscv64):
 *   - One command per line; whitespace-separated argv.
 *   - Lines starting with `#` (or empty / CR-only) are skipped.
 *   - No variables, no quoting, no redirection -- minimal by design.
 *   - First failure (non-zero return) aborts the script.
 *
 * Compatibility:
 *   M2-Planet C subset (no preprocessor macros, no enums). Source is
 *   kept structurally similar to the riscv64 hex0 sibling
 *   `kaem-optional.hex0` so both can be reasoned about together.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* my_spawn: load and execute a UEFI app, passing argv as load_options.
 *
 * UCS-2 argv encoding: UEFI's load_options is a wide string; we pack
 * args by writing each ASCII byte into the low half of a 16-bit slot
 * and zeroing the high half. That gives us a valid UCS-2 string for
 * any printable-ASCII argv -- which is all we need for kaem scripts.
 */
int my_spawn(char* file_name, char** argv)
{
	FILE* f; long sz; void* exe; void* cih; unsigned r;
	struct efi_loaded_image_protocol* ci;
	unsigned i; unsigned len; char* opts; char* wide; unsigned wlen;

	/* --- Load the .efi binary into a heap buffer --------------- */
	f = fopen(file_name, "rb");
	if(f == NULL) return -1;
	sz = _get_file_size(f->fd);
	exe = malloc(sz);
	if(exe == NULL) { fclose(f); return -1; }
	fread(exe, 1, sz, f);
	fclose(f);

	/* LoadImage with NULL device_path: pass the binary buffer
	 * directly so EDK2's broken riscv64 device_path resolver isn't
	 * invoked at all (see file header). */
	r = __uefi_6(0, _image_handle, 0, exe, sz, &cih, _system->boot_services->load_image);
	if(r != 0) { free(exe); return -1; }

	/* Grab the loaded-image protocol so we can stamp load_options
	 * and inherit our device handle for filesystem-relative opens. */
	r = _open_protocol(cih, &EFI_LOADED_IMAGE_PROTOCOL_GUID, &ci, cih, 0, 1);
	if(r != 0) { free(exe); return -1; }

	/* --- Build the argv-as-string buffer ---------------------- */
	/* Concatenate argv with single spaces: "argv0 argv1 argv2..." */
	len = 0; i = 0;
	while(argv[i] != NULL) { len = len + strlen(argv[i]) + 1; i = i + 1; }
	opts = calloc(len + 1, 1);
	strcpy(opts, argv[0]);
	i = 1;
	while(argv[i] != NULL) { strcat(opts, " "); strcat(opts, argv[i]); i = i + 1; }

	/* --- Convert ASCII -> UCS-2 ------------------------------ */
	/* wide[2*i] = ascii, wide[2*i+1] = 0 (calloc zeroed). */
	wlen = strlen(opts);
	wide = calloc((wlen + 1) * 2, 1);
	i = 0;
	while(i < wlen) { wide[i * 2] = opts[i]; i = i + 1; }

	ci->load_options = wide;
	ci->load_options_size = (wlen + 1) * 2;  /* bytes, including UCS-2 null */
	ci->device = _image->device;             /* inherit our device handle */
	free(opts);
	_close_protocol(cih, &EFI_LOADED_IMAGE_PROTOCOL_GUID, cih, 0);

	/* --- Run the loaded image -------------------------------- */
	r = __uefi_3(cih, 0, 0, _system->boot_services->start_image);
	free(wide); free(exe);
	return r;
}

int main(int argc, char** argv)
{
	char* sn; FILE* sc; int c; int i; int r;
	char* line; char* p;
	char** args;
	int na;

	/* === Open script file ====================================== */
	/* Default script name is "kaem.riscv64" if no argv[1] given. */
	if(argc > 1) { sn = argv[1]; } else { sn = "kaem.riscv64"; }
	sc = fopen(sn, "rb");
	if(sc == NULL) { fputs("kaem: can't open\n", stderr); return 1; }
	line = calloc(4096, 1);   /* line buffer (4KB cap) */
	args = calloc(64, sizeof(char*));   /* up to 63 argv slots */

	/* === Per-line dispatch loop ================================ */
	while(1)
	{
		/* read a line into `line`, NUL-terminated, capped at 4095 */
		i = 0; c = fgetc(sc);
		while((c != EOF) * (c != 10)) { if(i < 4095) { line[i] = c; i = i + 1; } c = fgetc(sc); }
		line[i] = 0;
		if((c == EOF) * (i == 0)) { break; }   /* clean EOF */

		/* strip a trailing CR (CRLF line endings) */
		if(i > 0) { if(line[i - 1] == 13) { i = i - 1; line[i] = 0; } }

		/* skip comments / blank / CR-only lines */
		if((line[0] == '#') + (line[0] == 0) + (line[0] == 13)) { continue; }

		/* echo command (kaem `--verbose` style: " + " prefix) */
		fputs(" + ", stdout); fputs(line, stdout); fputs("\n", stdout);

		/* tokenize on space -> args[] (in-place; nulls inserted) */
		na = 0; p = line;
		while(*p != 0)
		{
			while(*p == 32) { p = p + 1; }   /* skip whitespace */
			if(*p == 0) { break; }
			if(na < 63) { args[na] = p; na = na + 1; }
			while((*p != 0) * (*p != 32)) { p = p + 1; }   /* token end */
			if(*p != 0) { *p = 0; p = p + 1; }              /* split */
		}
		args[na] = NULL;
		if(na == 0) { continue; }

		/* execute -- abort entire script on first non-zero return */
		r = my_spawn(args[0], args);
		if(r != 0) { fputs("kaem: FAILED\n", stderr); fclose(sc); free(line); free(args); return r; }
	}

	/* === Cleanup =============================================== */
	fclose(sc); free(line); free(args);
	fputs("kaem: done\n", stdout);
	return 0;
}
