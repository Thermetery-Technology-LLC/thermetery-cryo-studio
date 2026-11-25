/**
 * E17 W1 — the top bar's freeze notice. One constant so a test can pin the words.
 * No link: whether the repository is public is not decided (D-E17-9).
 */
export const WEB_FREEZE_NOTICE = {
  /** The always-visible line beside the brand. */
  line: 'Web app frozen as of 2026-11-24: no new features. The desktop app is the current product.',
  /** Its title attribute. */
  title:
    "Numbers here can differ from the desktop app's, because the two engines have diverged.",
} as const;
