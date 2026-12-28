using System;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Windows.Forms;

[assembly: AssemblyTitle("译伴 · 实时翻译")]
[assembly: AssemblyProduct("译伴")]
[assembly: AssemblyDescription("英语到简体中文实时翻译")]
[assembly: AssemblyVersion("1.0.0.0")]
[assembly: AssemblyFileVersion("1.0.0.0")]

internal static class YiBan {
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
    static extern IntPtr LoadLibraryEx(string path, IntPtr reserved, uint flags);
    [DllImport("kernel32.dll", CharSet=CharSet.Ansi, ExactSpelling=true)]
    static extern IntPtr GetProcAddress(IntPtr dll, string name);
    [DllImport("user32.dll")]
    static extern bool SetProcessDpiAwarenessContext(IntPtr context);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    delegate int RunPython(int argc, IntPtr args);

    [STAThread]
    public static int Main() {
        try {
            SetProcessDpiAwarenessContext(new IntPtr(-4));
            string home=AppDomain.CurrentDomain.BaseDirectory;
            Directory.SetCurrentDirectory(home);
            string core=Path.Combine(home,"runtime","python312.dll");
            string script=Path.Combine(home,"app","yiban.py");
            if(!File.Exists(core) || !File.Exists(script) || !File.Exists(Path.Combine(home,"models","en-zh","model","model.bin")))
                throw new Exception("请将译伴.exe 和 app、models、runtime 文件夹放在同一目录。");
            IntPtr dll=LoadLibraryEx(core,IntPtr.Zero,0x1100);
            if(dll==IntPtr.Zero) throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
            IntPtr main=GetProcAddress(dll,"Py_Main");
            RunPython start=(RunPython)Marshal.GetDelegateForFunctionPointer(main,typeof(RunPython));
            string[] args={Path.Combine(home,"runtime","pythonw.exe"),"-B","-X","utf8",script};
            IntPtr argv=Marshal.AllocHGlobal(IntPtr.Size*(args.Length+1));
            for(int i=0;i<args.Length;i++) Marshal.WriteIntPtr(argv,i*IntPtr.Size,Marshal.StringToHGlobalUni(args[i]));
            Marshal.WriteIntPtr(argv,IntPtr.Size*args.Length,IntPtr.Zero);
            int result=start(args.Length,argv);
            if(result!=0) throw new Exception("无法启动本地翻译组件，请确认程序目录完整。");
            return result;
        } catch(Exception ex) {
            MessageBox.Show(ex.Message,"译伴",MessageBoxButtons.OK,MessageBoxIcon.Warning);
            return 1;
        }
    }
}
