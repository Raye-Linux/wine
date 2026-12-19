# TikTok LIVE Studio. The Store fetches TikTok's small downloader
# (tiktok_live_studio_downloader-...exe, no account needed), which fetches
# and installs the app in this same space.
name="TikTok LIVE Studio"
match="tiktok_live_studio* tiktok?live?studio*"
title="tiktok-live-studio"
# Its window and game capture lists only see Windows programs; with
# RAYE_WINDOW_SHARE=1 this space may list the desktop's own windows, which
# rayewinshare.exe shows to it as windows of its own (one each, kept off the
# screens), and win32u fills a capture of one with the window itself.
# No other space gets the list: the helper answers only this variable.
env="RAYE_WINDOW_SHARE=1"
companion="rayewinshare.exe"
