"""Errors written for people who have never opened a terminal.

Every failure says what failed, the most likely cause, and what to do next,
the same three-line shape BAKE_D1_CARS prints, so a user who has seen one has
seen both.
"""


class SetupError(Exception):
    def __init__(self, what, cause="", todo=""):
        super().__init__(what)
        self.what = what
        self.cause = cause
        self.todo = todo

    def render(self, title="JERICHO setup"):
        lines = ["", "%s: FAILED" % title, "  What failed : %s" % self.what]
        if self.cause:
            lines.append("  Likely cause: %s" % self.cause)
        if self.todo:
            lines.append("  What to do  : %s" % self.todo)
        lines += [
            "",
            "  Nothing in your game folders was damaged. Fix the problem above and",
            "  run this again. If you ask for help, include everything printed above.",
        ]
        return "\n".join(lines)
