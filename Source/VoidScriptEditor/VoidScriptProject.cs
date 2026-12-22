using System;
using System.IO;
using System.Text;
using FlaxEngine;

namespace VoidScript.Editor
{
    /// <summary>The active project's source-backed VoidScript configuration.</summary>
    public static class VoidScriptProject
    {
        /// <summary>Absolute descriptor path in Globals.ProjectFolder.</summary>
        public static string FilePath { get; private set; }
        /// <summary>Parsed document shared with source reflection and editor tools.</summary>
        public static VESourceDocument Document { get; private set; }
        /// <summary>Reflects the loaded settings library.</summary>
        public static VE_lib Library => Document == null ? null : new VE_SourceReflect(Document).GetLibrary("VoidProjectInfo");
        /// <summary>The last startup/load error, if any.</summary>
        public static string LastError { get; private set; }

        /// <summary>Loads the project descriptor, creating defaults only when the file is absent.</summary>
        public static bool Load(string projectFolder, string projectName)
        {
            VESourceDocument candidate = null;
            try
            {
                if (string.IsNullOrWhiteSpace(projectFolder) || string.IsNullOrWhiteSpace(projectName))
                    throw new ArgumentException("Project folder and project name are required.");
                if (projectName.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0 || projectName.IndexOf('/') >= 0 || projectName.IndexOf('\\') >= 0)
                    throw new ArgumentException("Project name cannot contain file path characters.");
                var path = Path.Combine(Path.GetFullPath(projectFolder), projectName + "Project.VoidProject");
                candidate = new VESourceDocument();
                if (!File.Exists(path))
                {
                    if (!candidate.CreateDefaultProjectSettings())
                        throw new InvalidDataException(candidate.GetLastError());
                    // Publish only a complete file; File.Move never replaces an existing descriptor.
                    var temporary = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
                    try
                    {
                        using (var stream = new FileStream(temporary, FileMode.CreateNew, FileAccess.Write, FileShare.None))
                        using (var writer = new StreamWriter(stream))
                            writer.Write(candidate.Generate());
                        try
                        {
                            File.Move(temporary, path);
                            Debug.Write(LogType.Info, "Created VoidScript project settings: " + path);
                        }
                        catch (IOException) when (File.Exists(path))
                        {
                            // Another writer created the descriptor. Load its file below.
                        }
                    }
                    finally
                    {
                        if (File.Exists(temporary))
                            File.Delete(temporary);
                    }
                }
                if (!candidate.Parse(File.ReadAllText(path, Encoding.UTF8)) || !candidate.ValidateProjectSettings())
                    throw new InvalidDataException(candidate.GetLastError());
                if (!candidate.ActivateProjectSettings(path))
                    throw new InvalidDataException(candidate.GetLastError());
                var previous = Document;
                Document = candidate;
                candidate = null;
                FilePath = path;
                LastError = null;
                if (previous != null)
                    FlaxEngine.Object.Destroy(previous);
                Debug.Write(LogType.Info, "Loaded VoidScript project settings: " + path);
                return true;
            }
            catch (Exception exception)
            {
                LastError = exception.Message;
                Debug.LogError("Cannot load VoidScript project settings: " + LastError);
                return false;
            }
            finally
            {
                if (candidate != null)
                    FlaxEngine.Object.Destroy(candidate);
            }
        }

        /// <summary>Publishes edited settings to the interpreter and compiler.</summary>
        public static bool Apply()
        {
            var success = Document != null && Document.ActivateProjectSettings(FilePath);
            LastError = success ? null : Document?.GetLastError();
            return success;
        }
        /// <summary>Releases the editor's active parsed configuration.</summary>
        public static void Unload()
        {
            if (FilePath != null)
                VESourceDocument.DeactivateProjectSettings(FilePath);
            if (Document != null)
                FlaxEngine.Object.Destroy(Document);
            Document = null;
            FilePath = null;
            LastError = null;
        }
    }
}