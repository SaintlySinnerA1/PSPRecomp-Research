# Coded Arms regression scenarios (tools/test/regress.ps1 -Game codedarms).
# Needs a save that has finished the first briefing, copied into <Runs>\save_main
# (never the real save: the runner works on a throwaway copy, and checks the
# real one is unchanged if RealSave is set in the local game list).
# Vblanks are deterministic: the same build and script reach the same frame.
# The opening movie and the intro text are software-presented, so no
# screenshots exist between ~400-700 and while they play.
@{
    Scenarios = @(
        @{
            # Konami logo -> skip movie -> title -> New Game / Load Game.
            Name   = 'boot'
            Stop   = 1300
            Script = '700:0x8;1000:0x8'
            ShotAt = @(300, 1200)
            Expect = @('Coded Arms console', 'SDLOADER_FIRSTLOAD')
            Forbid = @('Missing HLE import', 'Missing AOT')
        },
        @{
            # Load Game -> Single Player -> Terminal (save loaded: no name entry)
            # -> Start Battle -> Training -> tutorial pages -> key config ->
            # free control by ~4500. The Lua probe (test/lua) then checks the
            # player, the shared console and Coded Arms' own commands.
            Name     = 'training'
            Stop     = 6500
            FromSave = 'save_main'
            Script   = '700:0x8;1000:0x8;1200:0x40;1260:0x4000;1500:0x4000;1800:0x4000;1950:0x4000;3500:0x4000;3590:0x4000;3680:0x4000;3770:0x4000;3860:0x1000;3980:0x1000;4130:0x4000;4220:0x4000;4310:0x4000;4500:0x0:1900:128:0'
            Env      = @{ PSPRECOMP_LUA_DIR = '{repo}\profiles\codedarms\test\lua' }
            ShotAt   = @(1700, 2000, 4600, 6400)
            Expect   = @('\[probe\] in level pos=', '\[probe\] spawn ok', '\[probe\] console ok', '\[probe\] walk ok')
            Forbid   = @('Missing HLE import', 'Missing AOT', 'lua error')
            TimeoutMin = 12
        }
    )
}
