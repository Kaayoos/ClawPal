using ClawPal.Companion;

/* Checks written against the apps' numbers from before settings schema 14 name them through these. */
internal static class LegacyApps
{
    internal static string Key(int id) => DisplayApps.LegacyKey(id);
    internal static string[] K(params int[] ids) => ids.Select(DisplayApps.LegacyKey).ToArray();
    /* The keys switched off by an old enabled_apps bit mask (Home always stays on). */
    internal static string[] Off(int enabled) => DisplayApps.LegacyKeys.Where((key, id) => id != 5 && (enabled & (1 << id)) == 0).ToArray();
}
