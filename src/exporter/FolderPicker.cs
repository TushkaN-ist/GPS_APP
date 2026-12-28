using static Exporter.Languages;
using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Windows.Forms;

namespace Exporter
{
    // Use the Explorer folder dialog with address bar, search and Quick Access.
    // The .NET Framework FolderBrowserDialog offers only a directory tree.
    internal static class FolderPicker
    {
        private const uint PickFolders = 0x20, ForceFileSystem = 0x40, PathMustExist = 0x800, NoChangeDir = 8;
        private const uint FileSystemPath = 0x80058000;
        private const int UserCancelled = unchecked((int)0x800704C7);

        [ComImport, Guid("DC1C5A9C-E88A-4DDE-A5A1-60F82A20AEF7")]
        private class FileOpenDialog { }

        [ComImport, Guid("42F85136-DB7E-439C-85F1-E4075D135FC8"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
        private interface IFileDialog
        {
            [PreserveSig] int Show(IntPtr owner);
            void SetFileTypes();
            void SetFileTypeIndex();
            void GetFileTypeIndex();
            void Advise();
            void Unadvise();
            void SetOptions(uint flags);
            void GetOptions(out uint flags);
            void SetDefaultFolder();
            void SetFolder(IShellItem item);
            void GetFolder();
            void GetCurrentSelection();
            void SetFileName();
            void GetFileName();
            void SetTitle([MarshalAs(UnmanagedType.LPWStr)] string title);
            void SetOkButtonLabel([MarshalAs(UnmanagedType.LPWStr)] string text);
            void SetFileNameLabel();
            void GetResult(out IShellItem item);
        }

        [ComImport, Guid("43826D1E-E718-42EE-BC55-A1E261C37BFE"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
        private interface IShellItem
        {
            void BindToHandler();
            void GetParent();
            void GetDisplayName(uint type, [MarshalAs(UnmanagedType.LPWStr)] out string path);
        }

        [DllImport("shell32.dll", CharSet = CharSet.Unicode, ExactSpelling = true, PreserveSig = false)]
        private static extern void SHCreateItemFromParsingName(string path, IntPtr context, ref Guid iid, out IShellItem result);

        public static string Choose(IWin32Window owner, string path)
        {
            var dialog = (IFileDialog)new FileOpenDialog();
            IShellItem initial = null, folder = null;
            try
            {
                dialog.GetOptions(out uint flags);
                dialog.SetOptions(flags | PickFolders | ForceFileSystem | NoChangeDir | PathMustExist);
                dialog.SetTitle(T("BROWSE_TITLE"));
                dialog.SetOkButtonLabel(T("BROWSE"));
                if (Directory.Exists(path))
                {
                    var iid = typeof(IShellItem).GUID;
                    SHCreateItemFromParsingName(path, IntPtr.Zero, ref iid, out initial);
                    dialog.SetFolder(initial);
                }
                int hr = dialog.Show(owner.Handle);
                if (hr == UserCancelled) return null;
                Marshal.ThrowExceptionForHR(hr);
                dialog.GetResult(out folder);
                folder.GetDisplayName(FileSystemPath, out string result);
                return result;
            }
            finally
            {
                if (folder != null) Marshal.ReleaseComObject(folder);
                if (initial != null) Marshal.ReleaseComObject(initial);
                Marshal.ReleaseComObject(dialog);
            }
        }
    }
}
