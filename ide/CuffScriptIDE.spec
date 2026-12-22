# -*- mode: python ; coding: utf-8 -*-

a = Analysis(
    ['ide.py'],
    pathex=['..'],
    binaries=[],
    datas=[('../assets/cuffscript_symbol_512.png', 'assets'), ('../VERSION.txt', '.')],
    hiddenimports=[],
    hookspath=[],
    hooksconfig={},
    runtime_hooks=[],
    # Standard modules that PyInstaller finds but the IDE never imports: hashing (OpenSSL's libcrypto is most of it),
    # sockets, decimals, compression and the Unicode database. shutil and hashlib work without their optional parts.
    excludes=['_hashlib', '_ssl', 'ssl', 'socket', '_socket', 'decimal', '_decimal', '_pydecimal', 'lzma', '_lzma', 'bz2',
              '_bz2', 'unicodedata'],
    noarchive=False,
    optimize=0,
)
pyz = PYZ(a.pure)

exe = EXE(
    pyz,
    a.scripts,
    a.binaries,
    a.datas,
    [],
    name='CuffScriptIDE',
    debug=False,
    bootloader_ignore_signals=False,
    strip=False,
    upx=True,
    upx_exclude=[],
    runtime_tmpdir=None,
    console=False,
    disable_windowed_traceback=False,
    argv_emulation=False,
    target_arch=None,
    codesign_identity=None,
    entitlements_file=None,
    icon='../assets/cuffscript_symbol_512.png',
)
