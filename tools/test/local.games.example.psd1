# Where each game lives on THIS machine. Copy to C:\dev\recomp\local.games.psd1
# (or point $env:RECOMP_LOCAL at it). Never commit the real file: the paths
# lead to your own disc files and saves.
@{
    codedarms = @{
        Exe  = 'C:\dev\recomp\build\codedarms\profiles\codedarms\CodedArmsNative.exe'
        Boot = 'C:\dev\coded-arms\gameroot\PSP_GAME\SYSDIR\BOOT.BIN'   # from your own disc
        Root = 'C:\dev\coded-arms\gameroot'                            # folder holding PSP_GAME
        Runs = 'C:\dev\coded-arms\runs'                                # test output, test saves
        RealSave = 'C:\dev\coded-arms\build\codedarms\profiles\codedarms\SAVEDATA'  # optional: your real save, checked untouched after tests
    }
    mhfu = @{
        Exe  = 'C:\dev\recomp\build\mhfu\profiles\mhfu\MHFUNative.exe'
        Boot = 'C:\dev\mhfu\extracted\PSP_GAME\SYSDIR\BOOT.BIN'
        Root = 'C:\dev\mhfu\extracted'
        Runs = 'C:\dev\mhfu\runs'
    }
}
