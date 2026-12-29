// Entry point for the STAR-hosted build of richard's Advanced Time Sheet.
using System;
using System.IO;

namespace AdvancedTimeSheet
{
    internal sealed class StarSession
    {
        readonly string token, session, project, path, score;
        readonly int port, lightOpacity;
        readonly string lightScope;
        bool consumed;

        static string Take(string name)
        {
            var key = "STAR_ATS_" + name;
            var value = Environment.GetEnvironmentVariable(key);
            Environment.SetEnvironmentVariable(key, null);
            return value;
        }

        internal StarSession()
        {
            // Read once, before the editor or a native reader can start a child.
            token = Take("TOKEN");
            session = Take("SESSION");
            project = Take("PROJECT");
            path = Take("PATH");
            score = Take("SHEET");
            int.TryParse(Take("PORT"), out port);
            lightScope = Take("LIGHT_SCOPE") == "shared" ? "shared" : "drawing";
            if (!int.TryParse(Take("LIGHT_OPACITY"), out lightOpacity) || lightOpacity < 0 || lightOpacity > 100)
                lightOpacity = 50;
        }

        internal StarDesktop Bind(string file, string projectId, string native)
        {
            if (consumed || string.IsNullOrEmpty(file) || string.IsNullOrEmpty(path) ||
                port < 1 || port > 65535 || string.IsNullOrEmpty(token) || string.IsNullOrEmpty(session) ||
                string.IsNullOrEmpty(projectId) || projectId != project ||
                !string.Equals(Path.GetFullPath(file), Path.GetFullPath(path), StringComparison.OrdinalIgnoreCase))
                return null;
            if (!string.IsNullOrEmpty(native) && !string.IsNullOrEmpty(score) &&
                score.EndsWith(".sxf", StringComparison.OrdinalIgnoreCase) &&
                !string.Equals(Path.GetFullPath(native), Path.GetFullPath(score), StringComparison.OrdinalIgnoreCase))
                return null;
            consumed = true;
            return new StarDesktop(port, token, native, file, projectId) {
                ExpectedSession = session, LightScope = lightScope, LightOpacity = lightOpacity
            };
        }
    }
}
