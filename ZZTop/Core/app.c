/*
 * ZZTop cross-model Save / Revert / Quit.
 * Copyright (C) 2026, Dimitris Panokostas <midwan@gmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Save order matters. The firmware audio Save rewrites ZZ9000.CFG from its
 * cold-boot parse, so it runs first inside a settings guard that restores
 * any non-audio keys it reverted; the card-file save then re-reads that
 * result and applies the pending edits on top. The guard outlives a single
 * Save press: when the firmware is slow or the repair write fails, the
 * snapshot is kept and the next Save finishes the same transaction.
 */
#include <exec/types.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>

#include <stdio.h>
#include <string.h>

#include "zztop.h"
#include "audio.h"
#include "board.h"
#include "fwup_client.h"
#include "settings.h"
#include "frontend.h"
#include "video.h"

/* Upper bound, in ticks, for the firmware's asynchronous audio save
 * (temp file, backup rename, live rename on the SD card), measured on the
 * wall clock so slow mailbox replies count too. */
#define AUDIO_SAVE_TIMEOUT_TICKS (TICKS_PER_SECOND * 15)

/* Scanline registers, the applied gamma, the clock policies and the Zorro
 * III bus level as they were when ZZTop opened or last saved: Revert and
 * Discard put them back to exactly this. A gamma anchor of 0 means the
 * card has no gamma LUT. */
static UWORD scan_mode_anchor, scan_parity_anchor, gamma_anchor;
static UWORD rasterix_anchor, cpu_clock_anchor, z3_write_anchor;

/* An audio save in flight or a repair still owed (see file comment). */
static struct settings_guard guard;
static BOOL audio_save_running;

/* Only the policy is a setting, not the current frequency. */
static UWORD cpu_clock_policy(void)
{
	return board_cpu_clock() & ZZ_CFG_CPU_CLOCK_POLICY_MASK;
}

void app_init(void)
{
	scan_mode_anchor = board_scanline_mode();
	scan_parity_anchor = board_scanline_parity();
	gamma_anchor = board_gamma();
	rasterix_anchor = board_rasterix_clock() & ZZ_CFG_RASTERIX_CLOCK_ALWAYS_ON;
	cpu_clock_anchor = cpu_clock_policy();
	z3_write_anchor = board_z3_write();
}

static BOOL clocks_changed(void)
{
	return (board_rasterix_clock() & ZZ_CFG_RASTERIX_CLOCK_ALWAYS_ON) !=
		rasterix_anchor || cpu_clock_policy() != cpu_clock_anchor;
}

static BOOL register_live_pending(void)
{
	return board_scanline_mode() != scan_mode_anchor ||
		board_scanline_parity() != scan_parity_anchor ||
		(gamma_anchor && board_gamma() != gamma_anchor) ||
		clocks_changed() || board_z3_write() != z3_write_anchor;
}

/* Another program may change the bus level while ZZTop is open, on any
 * page. The model takes the level in use over before anything counts what
 * is unsaved or writes the file: a save that skipped it could leave a file
 * that boots on the level the user had just left. */
static void z3_write_follow(void)
{
	if (!board.has_z3_write || board_z3_write() == cfg.edit.zorro3_write)
		return;
	fe_flush();   /* typed text survives the page sync */
	settings_z3_write_follow_live();
	app_models_changed();
}

void app_pending(struct app_pending *out)
{
	ULONG restart = settings_restart_fields();

	out->card = settings_dirty_count();
	out->reboot = restart != 0;
	out->power = (restart & ~CFG_BIT(CFG_FAST_RAM)) != 0;
	out->live = register_live_pending() || video_live_pending();
	/* An unfinished audio save transaction keeps Save available. */
	out->audio = audio_pending() || audio_save_running || guard.valid;
}

BOOL app_has_changes(void)
{
	struct app_pending p;

	fe_flush();
	z3_write_follow();
	app_pending(&p);
	return p.card || p.live || p.audio;
}

void app_models_changed(void)
{
	fe_models_changed();
}

void app_tick(void)
{
	static UBYTE z3_write_divider;

	audio_tick();
	/* About once a second. */
	if (++z3_write_divider >= 10) {
		z3_write_divider = 0;
		z3_write_follow();
	}
}

/* Ticks since an arbitrary epoch, from the DOS clock. */
static ULONG now_ticks(void)
{
	struct DateStamp ds;

	DateStamp(&ds);
	return ((ULONG)ds.ds_Days * 24UL * 60UL + (ULONG)ds.ds_Minute) *
		60UL * TICKS_PER_SECOND + (ULONG)ds.ds_Tick;
}

/* Start (or resume) the firmware audio save and repair what it reverted.
 * TRUE only when the audio state is on the card and every non-audio key
 * is as it was before the save. */
static BOOL save_audio(void)
{
	static char msg[96];
	enum audio_save_state state;
	ULONG deadline;
	UWORD st;

	if (!audio_save_running && !guard.valid) {
		if (!settings_guard_begin(&guard)) {
			fe_status("Could not read ZZ9000.CFG; audio not saved");
			return FALSE;
		}
		if (!audio_save_start(msg, sizeof(msg))) {
			guard.valid = FALSE;
			fe_status("%s", msg);
			return FALSE;
		}
		audio_save_running = TRUE;
	}

	if (audio_save_running) {
		fe_status("Saving audio settings...");
		deadline = now_ticks() + AUDIO_SAVE_TIMEOUT_TICKS;
		state = audio_save_poll(msg, sizeof(msg));
		while (state == AUDIO_SAVE_RUNNING && now_ticks() < deadline) {
			Delay(5);
			state = audio_save_poll(msg, sizeof(msg));
		}
		if (state == AUDIO_SAVE_RUNNING) {
			fe_status("Audio save still running on the card; press "
				"Save again to finish");
			return FALSE;
		}
		audio_save_running = FALSE;
		if (state == AUDIO_SAVE_FAILED) {
			/* A failed firmware save may still have touched the file:
			 * repair it before reporting. */
			st = settings_guard_end(&guard);
			if (st == FWUP_OK)
				fe_status("%s", msg);
			else
				fe_status("%s; restoring other settings failed: %s",
					msg, fwup_strerror(st));
			return FALSE;
		}
	}

	st = settings_guard_end(&guard);
	if (st != FWUP_OK) {
		fe_status("Audio saved, but restoring other settings failed: "
			"%s. Press Save to retry.", fwup_strerror(st));
		return FALSE;
	}
	return TRUE;
}

BOOL app_save(void)
{
	static char msg[96];
	struct app_pending p;
	enum cfg_field bad;
	BOOL ok = TRUE;

	fe_flush();
	z3_write_follow();
	app_pending(&p);

	if (p.card && !settings_validate(&bad, msg, sizeof(msg))) {
		fe_show(bad == CFG_MAC ? FE_PLACE_MAC : FE_PLACE_HDF);
		fe_status("%s", msg);
		return FALSE;
	}
	/* A cancelled or timed-out live request leaves the capture model
	 * touched but unconfirmed with nothing staged: check live state too,
	 * or Save (also from the quit requester) would report success. */
	if ((p.card || p.live) && !video_save_check(msg, sizeof(msg))) {
		fe_show(FE_PLACE_CAPTURE);
		fe_status("%s", msg);
		return FALSE;
	}

	fe_busy(TRUE);
	if (p.audio) ok = save_audio();
	if (ok && p.card) {
		UWORD st;

		fe_status("Writing ZZ9000.CFG...");
		st = settings_save();
		if (st == FWUP_OK) {
			video_saved();
		} else {
			fe_status("Saving ZZ9000.CFG failed: %s", fwup_strerror(st));
			ok = FALSE;
		}
	} else if (ok && p.audio) {
		/* The guard may have rewritten the file: re-read it so the
		 * model matches the card. */
		settings_load();
	}
	if (ok) app_init();   /* the running state is now the saved state */
	fe_busy(FALSE);

	if (ok)
		fe_status("%s", settings_saved_message());
	app_models_changed();
	return ok;
}

/* Finish an audio save the guard still covers (one that outlasted the
 * Save wait, or whose restore write failed) before anything reloads or
 * abandons ZZ9000.CFG: otherwise the firmware's rewrite of the non-audio
 * keys would stand. TRUE when no guarded save is outstanding. */
static BOOL settle_audio_save(void)
{
	if (!audio_save_running && !guard.valid)
		return TRUE;
	fe_busy(TRUE);
	(void)save_audio();
	fe_busy(FALSE);
	return !audio_save_running && !guard.valid;
}

BOOL app_revert(void)
{
	static char msg[96];
	BOOL ok = TRUE;

	fe_flush();
	/* save_audio() has put the reason on the status line. */
	if (!settle_audio_save()) {
		app_models_changed();
		return FALSE;
	}
	fe_busy(TRUE);
	if (!video_revert(msg, sizeof(msg))) {
		fe_status("%s", msg);
		ok = FALSE;
	}
	board_set_scanline_mode(scan_mode_anchor);
	board_set_scanline_parity(scan_parity_anchor);
	if (gamma_anchor && board_gamma() != gamma_anchor)
		board_set_gamma(gamma_anchor);
	board_set_rasterix_clock(rasterix_anchor != 0);
	if (cpu_clock_policy() != cpu_clock_anchor &&
	    !board_set_cpu_clock(cpu_clock_anchor)) {
		fe_status("Could not restore the CPU clock policy.");
		ok = FALSE;
	}
	if (board_z3_write() != z3_write_anchor &&
	    !board_set_z3_write(z3_write_anchor)) {
		fe_status("Could not restore Zorro III writes.");
		ok = FALSE;
	}
	/* The gadget follows the register even when a later restore fails
	 * and the settings are not reloaded. */
	settings_z3_write_follow_live();
	if (ok && audio_pending() && !audio_revert(msg, sizeof(msg))) {
		fe_status("%s", msg);
		ok = FALSE;
	}
	if (ok) {
		settings_load();
		video_init();
		fe_status("Reverted to the saved settings.");
	}
	fe_busy(FALSE);
	app_models_changed();
	return ok;
}

BOOL app_quit_allowed(void)
{
	struct app_pending p;
	LONG choice;

	fe_flush();
	while (!settle_audio_save()) {
		choice = fe_ask("Retry|Quit anyway|Cancel",
			"An audio save has not finished, so ZZ9000.CFG may still "
			"hold older copies of your other settings.");
		if (choice == 2)
			return TRUE;
		if (choice != 1)
			return FALSE;
	}
	z3_write_follow();
	app_pending(&p);
	if (!p.card && !p.live && !p.audio) return TRUE;

	if (p.live || p.audio) {
		/* Live changes are already on the card's hardware: they can be
		 * left there without saving. An Amiga warm reset does not
		 * undo the clock policies. */
		choice = fe_ask("Save|Keep unsaved|Discard|Cancel",
			"Save changes to the card?\n\n"
			"Keep unsaved leaves live changes running.%s%s\n"
			"Discard undoes unsaved changes.",
			(settings_restart_fields() & cfg.dirty) ?
				"\nFile-only edits will be lost." : "",
			clocks_changed() ? "\nClock changes survive an Amiga reset." : "");
		switch (choice) {
		case 1: return app_save();
		case 2: return TRUE;
		case 3: return app_revert();
		default: return FALSE;
		}
	}
	choice = fe_ask("Save|Discard|Cancel",
		"You have %u unsaved change%s.", (unsigned)p.card,
		p.card == 1 ? "" : "s");
	switch (choice) {
	case 1: return app_save();
	case 2: return TRUE;
	default: return FALSE;
	}
}
