/* #######################################################################
 * vms-flow.c - the VMS backend's session state-machine test, the
 * RUN half of make vmscheck (gate use only, not shipped).
 * purpose:
 *     Drive io_vms.c's prompt overlay lifecycle against the no-op
 *     SMG stubs: the session opens on the first prompt write, the
 *     first write to another window ends it (the delete-based
 *     teardown), and the NEXT prompt write must re-create the
 *     display and open the session again - the exact chain whose
 *     re-create was dead code through put_text's availability gate
 *     (the "no input line shown" round: the teardown zeroed have[],
 *     put_text returned before prompt_session, and the prompt window
 *     never came back; the startup "new file" warning consumed
 *     session 1, so no prompt ever displayed again). A compile+link
 *     gate cannot see dead control flow - this test can.
 * notes:
 *     The backend is INCLUDED as source, not linked, so this test
 *     can see its statics (have[], prompt_pasted, the tracked
 *     cursor): the state machine is the thing under test. The stubs
 *     make every SMG call succeed, so this is a control-flow test,
 *     not an SMG-behavior test - the runtime truth stays the
 *     maintainer's VAX pass. helplines/editlines are the only core
 *     globals io_vms.c touches; they are defined here (ts.c is not
 *     linked - it owns main()).
 * ####################################################################### */

#include "../src/io_vms.c"

int		helplines = 0;		/* io_vms.c reads this		*/
int		editlines = 0;		/*   and writes this		*/

static int	checks = 0;		/* the run's own bookkeeping	*/
static int	fails = 0;

/* #######################################################################
 * static void check (char *what, int cond)
 * purpose:
 *     Record one assertion's result; count the failures.
 * returns:
 *     Nothing.
 * parameters:
 *     char *what: the assertion's description.
 *     int cond: the asserted condition.
 * ####################################################################### */
static void check (char *what, int cond)
{
	printf ("%s %s\n", cond ? "ok  " : "FAIL", what);
	checks++;
	if (!cond)
	{
		fails++;
	}
}

/* #######################################################################
 * int main (void)
 * purpose:
 *     Run the overlay lifecycle against the stubs and report.
 * returns:
 *     0 when every check passed, 1 otherwise (the gate fails).
 * ####################################################################### */
int main (void)
{
	ts_term_init ();
	check ("init leaves the prompt display uncreated (per-session)",
		have[TS_WIN_PROMPT] == 0);
	check ("init leaves the overlay unpasted", prompt_pasted == 0);

	/* session 1: the startup warning's write opens the overlay. */
	ts_set_cursor (TS_WIN_PROMPT, 0, 0);
	ts_addstr (TS_WIN_PROMPT, "new file");
	check ("the first prompt write creates the display",
		have[TS_WIN_PROMPT] == 1);
	check ("the first prompt write opens the session",
		prompt_pasted == 1);
	check ("the col-0 prompt covers the full row",
		wox[TS_WIN_PROMPT] == 0 && wwid[TS_WIN_PROMPT] == TS_COLS);
	check ("the write lands at the tracked cursor",
		wcol[TS_WIN_PROMPT] == 8);

	/* the first repaint of another window ends the session and
	 * deletes the display (the delete-based teardown). */
	ts_addstr (TS_WIN_EDIT, "x");
	check ("a write to another window ends the session",
		prompt_pasted == 0);
	check ("the session end deletes the overlay display",
		have[TS_WIN_PROMPT] == 0);

	/* session 2: the re-create path - dead code before the gate
	 * reorder, the regression this test exists to pin. The
	 * pending cursor must survive the transparent re-create. */
	ts_set_cursor (TS_WIN_PROMPT, 0, 12);
	ts_addstr (TS_WIN_PROMPT, "again");
	check ("the next prompt write re-creates the display",
		have[TS_WIN_PROMPT] == 1);
	check ("the next prompt write opens the session",
		prompt_pasted == 1);
	check ("the pending cursor survives the re-create",
		wcol[TS_WIN_PROMPT] == 17);
	check ("the col-12 prompt starts its overlay at column 12",
		wox[TS_WIN_PROMPT] == 12
		&& wwid[TS_WIN_PROMPT] == TS_COLS - 12);

	/* The pending teardown - the curses touch-and-repaint timing:
	 * ts_touch(EDIT) is the mark prompt() leaves; the overlay must
	 * survive the mark itself (the prompt is being answered), and
	 * the next non-prompt refresh executes the teardown - how a
	 * message dismisses on ANY key, even when the cycle writes
	 * nothing. */
	ts_touch (TS_WIN_EDIT);
	check ("the touch alone keeps the overlay up",
		prompt_pasted == 1);
	ts_refresh (TS_WIN_EDIT);
	check ("the marked refresh tears the overlay down",
		prompt_pasted == 0);
	check ("the marked refresh deletes the display",
		have[TS_WIN_PROMPT] == 0);
	check ("the mark is spent", prompt_pending == 0);

	/* The chained-message case (the ^K- hint's session still open
	 * while its menu key is read, the abandon prompt landing at a
	 * different column): the session must FOLLOW the new column -
	 * writing into the hint's tiny overlay would put the message
	 * at a negative offset and smg$put_chars would swallow it. */
	ts_set_cursor (TS_WIN_PROMPT, 0, 74);
	ts_addstr (TS_WIN_PROMPT, "hint");
	check ("the menu hint opens its own overlay",
		prompt_pasted == 1 && wox[TS_WIN_PROMPT] == 74);
	ts_set_cursor (TS_WIN_PROMPT, 0, 45);
	ts_addstr (TS_WIN_PROMPT, "chained");
	check ("the chained message re-creates the overlay at its column",
		prompt_pasted == 1 && wox[TS_WIN_PROMPT] == 45);
	check ("the chained message writes at a valid in-span offset",
		wcol[TS_WIN_PROMPT] >= wox[TS_WIN_PROMPT]
		&& wcol[TS_WIN_PROMPT] - wox[TS_WIN_PROMPT]
		< wwid[TS_WIN_PROMPT]);

	/* The newline semantics: put_text splits at '\n' with
	 * waddstr's row advance - the multi-line writers (the ^K I
	 * info screen) rely on it. */
	ts_set_cursor (TS_WIN_EDIT, 3, 0);
	ts_addstr (TS_WIN_EDIT, "one\ntwo");
	check ("the newline advances the tracked row",
		wrow[TS_WIN_EDIT] == 4 && wcol[TS_WIN_EDIT] == 3);

	ts_term_done ();
	printf ("vms-flow: %d checks, %d failed\n", checks, fails);
	return (fails == 0 ? 0 : 1);
}
