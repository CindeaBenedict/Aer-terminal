# SHA-1 → SHA-256 repository migration (2026-12-06)

The repository was converted to SHA-256 object IDs at the owner's request (GitHub repo is SHA-256).
History was replayed with `git fast-export --all | git fast-import`; all 90 commits were verified
identical in paths, modes and file contents. Commit IDs cited in docs were rewritten; this table
maps every old ID to the new one. The old repository is kept at ../native-terminal.git-sha1-backup.

| Old (SHA-1) | New (SHA-256) | Subject |
|---|---|---|
| 3ca18355db9a537d997d317e2ae76da88a6f0561 | 75faf588e79c30d988dd847616562df804e68ed2cccd9af49f9eb2bdf4908e5e | M0: project kit, ADR drafts, environment inventory, PTY baseline |
| 03d9fe8a919ae5a30f1dd514e38363a58a94d58e | 9d6d9be619162cd4c78dd4d726f3ffe44faf3f1a82ca6bcb004377bbff645a9a | M1: nt_term public interface, root CMake, M1.1 task card |
| 386ed76bdc9ebc2b188d077d985b2baf3ff0bf65 | 297783dc91d2021b769c89f43bc39d75eaeffe6edc561ef4e7c7fc8c301368ca | M1.2: PTY spawn/lifecycle with bounded write queue, epoll loop, headless front-e |
| 2191b96cdcc9331bb9176d689e9aca4c2a83387d | c9b9a5a97ca71c0c127b3e1f2e4c2737d638a4ee065e2903701a947070c87260 | Config: schema-driven settings with validation, comment-preserving atomic save |
| b3c191d306359f82d3cc6f997f0abdc43efd14a3 | cba0bdf230e01f72d88abe2abcdfaff3e37c5947bf6f88697dff3402720a59cf | Render: CPU raster primitives, row renderer, procedural box drawing, theme token |
| c61c44216c9a1f0bc57c9a518b8cbda5abd6d95e | 0966a81c45f7fcedbe994824d7dd6f6a87b22ef68aa7a75b955a2fd37ad78342 | Layout: pane tree with splits, directional focus/swap, resize, zoom, balance, te |
| 4ee4bfb36744dc6c91fd9d7c4b73417448f21ef3 | b8be251b9a71890cf0ca5944bd8d8587c4fb91c5dd110cb57a1580dcb5c6d303 | M1.1/core: nt_core VT parser, grid, scrollback, wcwidth, tests, fuzz target, ben |
| 9ce5523c4591979da8cf9bddaf9c432ffecbb75b | c9720a79147f5a2bb6eda2ffe65b46ab69406330f9e31ef97092694eeaf42c19 | Merge M1.1/core: nt_core VT parser, grid, scrollback, wcwidth (reviewed) |
| 92082c9407ba40753be4e739c1231ee0b170d1a9 | 26312e8e3202b3ba80729074192fda6181e5e38010f7f4521ff7f11071a2627a | Integrate M1.1: close inherited fds in PTY child, fix headless test escapes, -Wc |
| 6bfa235cf58ee76e8d70b2321b0a483cf7514895 | becd911b771799aede03e39bfe5926edff1b4dca1282627d0a887d7af05b71ed | Core: DEC special graphics charset (ESC ( 0 / ESC ) 0, SO/SI, saved by DECSC) |
| c56da133dd01ecd9ed2e58fa901ea18d4027c880 | 6cea41eda9ce6ee9ada1c33bee2e68cff12cac2d823a1dbdb66422ded96b4b87 | STATUS: M1 headless slice evidence, benchmarks, blockers |
| d9307901b7f29e67e1324a6c38982780ed284c66 | b029b7076eb2394f307e17268027f7bcaa5f7736daa96fb035d4c0ea7ff7fab5 | gitignore agent worktrees |
| 49a74d28aaf600abcff048f583d6d3655079e7cf | d8b575d1db7477ecb3b22c4c551aeba480900b6fc51fd2e8caffe160da7011a8 | M1.3: native Wayland GUI terminal |
| f89773b31a7c20ebb655bd33e37433bec8663ad8 | 7022e2a8f03198ff49d5b24e7f06a4d57ddf109ed83f195d6716a1e668faf6a5 | M1.4: startup/PSS baselines vs kitty, GNOME Terminal, Ptyxis; screenshots; STATU |
| 74427280d0c480bcec094da9a3c2065d8385894c | d25b571e08d664ef688410d07409678eab485ccdae2d72b65c4d641e530e22ad | M3: O(1) wcwidth table, word-wise scrollback trim; benchmark suite v1 and A/B ha |
| 4748968cfec78042d9f84a1ad9189228b5267de8 | c78321f5cb4f6f763b5a52a205467098f28bdca61950f37cf7cf92afa68a1285 | M3: startup overlaps font discovery with compositor configure; lazy Compose; res |
| 446299a572939dd31f233461fbb2dbea75da9221 | 832dd736839909f8e456e72e665405e0a51428d73c37f907c7c3fafcfaf0e06f | M3: font match cache with background fontconfig re-validation (self-healing) |
| f87f79ee99ddf2c3d66935081de374faed30ba89 | 34daf561608671742724df794697586ddfbd4ea6d3442680034332ec29cfafb9 | M3: in-window drain benchmark; nt vs kitty 0.55-0.58x drain time on 4 workloads; |
| d60fa1698646b6447039d32c13cf60016eb3b7c6 | b79b3076f596f12607d42700794c22beb0919e3fe4b96c88429e21e03494cb3c | STATUS: M3 progress, blockers (verification tools, competitors, governor) |
| 1f1b18ce01bb93f214f1aed84fe0b0beebcf23d7 | de7b1e1d7813c11596b428fb9498730411c0cb3a27b455992fe27bb5ecba8d68 | M3: idle CPU/wakeup benchmark; steady idle nt 0/0 vs kitty 0/0 (tie) |
| b884ce509737d4a251f4d75b73d72c7d428dad69 | 447918619b78022e09310b7ec6f4b91b5a6fd26d090261859d2fbd551a4a28c2 | M3: circular scrollback arena (exact memory bound, no per-line malloc); resource |
| 451bc77c2eb2b4f1392a0e7c479d93fdcef052a1 | 9d6e6de33a14f3a9f31e19b8395420427d323750e184454474d2eb902c7a35d0 | M3: output-to-commit latency histogram (NT_TRACE_STARTUP); baseline p50 1.0 ms p |
| 6edfcca2c5422a551a3ad79e0799faeb5c2f86d8 | ef880a0538cc9af0c07a42be09e0f8c2ef018683137b62d1fa48d2fdfc43b951 | M2: combining marks (interned per-terminal mark table), rendered, copied; matche |
| 706f6d223396970155456f10c7b995f045747a57 | 24fef9097c164fe15534d75c84cf03ff2cb4ebdf950b3e0f7cf60cb3ad0eb92d | M3: startup/PSS re-run vs kitty, GNOME Terminal, Ptyxis: nt first frame 23 ms, i |
| d5995f2144ce4621de45543925e371acad78233c | dbea54ea0a2ec3c34494d661ba24e26bc9cd3bc99880cd80202f01d7cbc995db | Skills: concrete nt-benchmark/nt-optimize procedures (M3 harnesses, acceptance,  |
| 8596cff79831c05178c569ad1d0009a715697cfa | c55b8ba47d7438018259846d71dc32e24e34388929d0365ce6215950b69fbb37 | M3: bench_render (full-frame renderer benchmark); warm 0.27-0.30 ms/frame, cold  |
| ce15ba242cdf71edd8c683fb4c878640e28b62c6 | fa269f741d4275f4f7acc5cc3832a58bd15c8290b90a21b335e0d706cfabc3a2 | bench_render: wait for font validation by default; correct cold-unicode attribut |
| e7fefa5f5e2de7ba36d2bd04e17c955d01a0748f | 12058b005735b100c1ec825c7371a8d61151418247f47a0031adcc5098d65cc4 | Methodology: hybrid core placement changes render time up to 5x (P 0.32 / E 0.46 |
| 9405827dbeca7e96d269d3e5531d66798dc00764 | 184fb8611ffe7fafa9ac0effc6240b49ddebb27117570d01b8adf5a841d163b5 | Security review fixes: clamp copy/word selection to window width (H1), cap mark- |
| 545e3e8533c6840d3d86abebcf8f0d3b0d9ff012 | 1ffd826719762ea50b0966b5f99af8f10d565816180a37775402593394fdc89c | STATUS: M3 progress (E6, F1, C2, review R1), next actions |
| bb0d0f4ff420cb9e13516402f0f0d9de5c1b8fec | ac2d19a08d398f2c5fe5c6dc4a5097255f9f8eaed0c1be16b0298762d77f0926 | GUI: key->commit latency percentiles under NT_TRACE_STARTUP (owner typing run pe |
| bf88929f55bee63bae72f20a75aee68aaa914d98 | f966212d0aecdb5bac9dc7cee9b776ad1cba15e528e78df8c9a1505606d72264 | M3 E7: CSI parameter fast path, sgr +12.1% [1.104,1.143] |
| 5c2f776bee98b30daf4349e3cad9c3c58a50f868 | 26c67609ebdcdab18e96d2387e9472c7fa03ac78f7d6db224521960003444731 | STATUS: E7 accepted, fuzz pending |
| a49b7e7cc9f3554ad01f63f5aab1b1860d4c9bd9 | c71748a20c3a42e058d316284b1ec56988472152f228330f1a33303c80242b34 | E7 fuzz clean; fix review L5 (quiesce font validator before re-open) and I4 (inl |
| ca5658d729a6c87bc7c705440af89e36ff24f1d6 | 87e88dc9368320bf13704d10985d7809bdea38bd9a0b2ddc0f1e369215d50eee | STATUS: task card M1.4 independent review |
| 30f26cb08073fb047f3bb50ae3c86ffa22469820 | 460e31a5a54818b3964fe49086640c9ec01e66ea4658833fc6128b4a90c8857a | M1.4 security review fixes: bounded clipboard send (F1), UTF-8-safe title cut (F |
| c612d934b5c339366b78e5583eb597e5f1df212a | 632540701cd6aa6ea6278ff8626b58851f429604feae6c14dbbc6d113cf5376c | M1.4 re-review: destroy unannounced selection offer, paste length overflow guard |
| 25b557bb55d4a7b85cca6ab00c06d1816c188f1c | 2180f0a1645401e1c38aa24aa4b86860450398038db247eb09813de695272ce1 | QA M1.4: hostile-input negative tests (core, pty, input), fuzz wide-pair invaria |
| a3589c0eb02e87c9fb9f97d49740401cf67fbfca | a46545c1729ffe23207cf51e05f0cd129c8073e54b9644867b6d9dc5580e5978 | M1.4 QA findings: strip ALM/invisible format chars from titles (K1), restore pen |
| 51f2b3d66522c60635652f786645ff5647520475 | 4632561831dc3ad94272195b363c08e861f8013e45227a6cb2b8fcb3b40d60d6 | STATUS: M1.4 independent review done; owner interactive check remains |
| 11da791dd47be14f41aefa7a05f33e1298b747d2 | bd5ca2eed6467436d3bc8e85bab83516cd47cb7e9e0a3608014ba64d64932246 | Owner goal aer: phased plan (A1-A7, V); status report PDF and review JSON |
| d6b4d666f67da543ce9f5df23feae5e7fd392b53 | feef9cd1bfffea38b0fce5bfa0993fc509067f7e8ae97e19e34dc927694d2573 | A1: rename nt to aer (binary, symbols, headers, app_id, tools), nt.conf fallback |
| 48d15120b24203e12ae6d29228ac23a4efb8abab | 5b8521ae028cf226420906b0c3190fb21e38d264a516423a8a6647886623986b | A2: spawn prepares envp, PATH lookup and argv before fork; child is async-signal |
| 9e9e90c82828eb5f4496d542d7e0587f149a324a | 5d942610e16332bf25b01fd4e4953fd3b9b5132cff057bb33a274d9fe2cd7093 | A2: asynchronous clipboard send (refcounted snapshot, <=4 transfers, 5 s deadlin |
| 43bc086b29703251469e4adf16216fed52553cd0 | 8afab3e067dd21642c364b5dcff0d9682f0da56af4472bf3f6f783d135a77eaa | A2 review fixes: bare command not on PATH exits 127 instead of resolving against |
| 816d0f75d54c481f14b5910d2ee70a5569d5c10e | 2a698d431a509410126fb65915a685c05770dfe7987797f58de8a95aa793aaad | A3: mouse reporting (9/1000/1002/1003, SGR 1006, SGR-pixels 1016, Shift bypass), |
| 226b3a8cbd5fa3de9a77c5f78172b07da109144d | e88c15d645489530c93336910610cddae6cbcda372c7107508bc3ba3d3938cb0 | STATUS: A2 done with review, A3 mouse/focus/sync progress |
| 5365e279e6d1e4b3fc9f553639476360bf7cc237 | de9cd363480f94122e9d69edd713e3e42ef14c6ecb6ab8db268dab2d81c6ff5a | A3: OSC 52 clipboard write (strict base64, read requests never answered, primary |
| a056516ce602bf3ec0f74731cba5292f12c8bb3d | dff51d255211b390bf9de9d87ddd1f902ae7716bc75abc36ab058b67f9b1bbe1 | A3: aer terminfo entry verified against the core (every non-key string capabilit |
| 1bc4610fdf5114fcf6dc15f22f5557a6dae2d7f5 | 529de00337f63bdf6c629319834b340542ddc862816aa2ec5b1fe08d1c436789 | A3: scrollback search (Ctrl+Shift+F): logical lines across soft wraps, wide char |
| 4191e47aab339b76e955be7450af0ceecb4da389 | 331ab4cb8cdf323ad325ac43017a56bee4f1c5d8e46a766ad109ed5d12f2680c | A4: configurable shortcuts: [keybindings] schema section (AER_CFG_KEYS chord typ |
| 0959baa4700c92397195211cb836c753d00e2f56 | 454125f65237f55be0d8b3aa52df539f60c42d42e4548de6fe9726128e3281ef | tests: pty zero-length write asserts nothing is queued (<=), not an exact count; |
| 5921da7a62721b354acb318011f871c81770fe0e | 05751821ca1012f675db509665b0522c5f19cc0a6458cf99068064ea51dab065 | STATUS: A3 OSC 52/terminfo/search, A4 keybindings, binary growth accounting |
| 7c6501c00a3b0218c54b5d562ff6a05820815a88 | 7da29c6fc065ee5b07a987a68066604d45449b195d568cf44c7d78fdf9115acc | A3-reflow: primary-screen reflow on resize (logical lines across screen and scro |
| 32d83a558b41cd83153c062ea98e1aa841519ccc | a9dfd5299b306cbfca710be65e8d0658d62e3023f9de3226b7467119a0cf43aa | Merge A3-reflow (nt-terminal worktree, base 5365e27): primary-screen reflow on r |
| 01bb67d5c6369d90099aa44bbbd8080150aba8ce | a6f4e641aa38efb97a37476d1c98399b50b2aa0ded983354550ce7ca80392aea | A3 reflow integration: test_core resize expectations (growing pulls history back |
| 9ce9014011ca8dc1fa534e9c5006364e055d7456 | aab3e7ced0a081dac386e74d3f02b7343d4f1977e8ef40b2318b10ab32a3641d | STATUS: reflow merged with evidence; next A4 pane refactor |
| 391ee2b91daa2aa2d7778d34c03728a6a512556c | 5f29911ccb15c81614dc8126b1792499f836d88b5463eca3efcb9a86fc73eced | A4 panes, splits and tabs: gui refactor to pane struct + aer_layout per tab, tab |
| 8a73164ad4ca648b6fa25a249c464fb7f2496c9d | de7b8b45374fde7499ca6d75a13afbc957fd533de00da2567ec7551cfe064262 | A4 review fixes + OSC 7: pointer release finishes in the pane it began in (no st |
| 010beb2c57b94220f60a44c926653095276aef7d | 7c3efce43d6f594293cf917421c9741fa83bf43b78de0def5a45aabde2b1d559 | A4 pane resize keys (alt+shift+arrows) and balance (ctrl+shift+b), configurable |
| f5566e1d793b37fe41dcae934469e850aa342438 | c1dec0059ee8bc975baeef32b0bccf69c2fedfa90d36952b398d4921474aeefe | A4 divider drag: aer_layout_divider_at/aer_layout_drag with tests, resize cursor |
| bb124bd3a0d75acbf0ac7ac6e09889d608d8b39e | 71a5409038edf9eec4a2ccaf0b811fa9ea6f5ed39f645cc7c69295e57ee66bdd | E10 ground-state UTF-8 text run: unicode +14.5% [1.141,1.152], mixed +9.7%, no r |
| e9fd553e6d7eb0b8c52e1fb3d0e7d15fcb765c0c | cb2c92593632b6e474b9953f193e8b1ac3aeba0193512c99772ba675f2cc9beb | E12 MAP_POPULATE for shm buffers: configure->first frame sent 5.00->4.23 ms [0.8 |
| 9babb08f5f14569777a1b5b9a085e886a45a9c94 | 0df990792a13424ef20ac9550b1e9c8a52b237d9ff11c7d3f1eb0c5371d773d3 | E13 lazy bold/italic faces: idle PSS 5212->4545 kB; launch_ns/stamp_ns harness:  |
| 22a49839b31dc4bfae9a77f06518844644ca08a4 | 48856d4c0d97dd391df0637434f38b7e409d7af5da5cb29714d72946894f3b77 | E14 malloc_trim after startup: idle PSS 4555->4487 kB |
| 6cd4fb99c8a72e9564b4efcc0005bea7e4e153c8 | 206dc66f06ce29d276c7e9969d7704098acf4bf55732e73da23bbc6ba931d080 | E15 rejected: zero-extent row clear regressed all workloads (0.915-0.982); refut |
| 108c678d4304c4dc39497011ec4b86cb147d9e63 | a2b951ce16aac686e21db8b0e79137be989aabcc69005e34e88e23a9c8b6ac12 | STATUS: performance goal #2 progress, measurement corrections, blockers |
| 6ad5e6e6dd70ccbf34a1569ca61f91e5790e2597 | 56c1f91f7c581f0f04e303494eb6300c609aa9a01cc793216a091e76327beb23 | ADR-0003 amendment (owner-approved): 12-byte cell behind accessors, private layo |
| 8ec35a71c722776c60616e45474e617ed0f5f046 | 59d2a293b26b9394ec416b0a609093120c24e7d1ca330bd2cfca2c8e23498c7d | E16 12-byte cell behind accessors (ADR-0003 amendment): ascii +7.4%, holdout +7. |
| 85c86de6bfef7f540cdbffdadddf22f9dd6192b1 | 9f6682d8c3200db9a570940c717825763ba19dfc1143ea450c0d751933b98b72 | bench: competitor startup/PSS harness, zt in drain.py; zt v0.11.0 and kitty 0.45 |
| d70e31bcb5d0af97a0ba67c43539113edab3c6bb | 47480955371b268af4c9b8c0b2fd81c2cd064a44103af7da289ffff1b319a1a0 | STATUS: E16 accepted, competitor results (zt/kitty), next: ascii drain vs zt |
| 3b0a8efbb3a620c1082b20f80c9b944ec92d439d | e2bc37e123dbe612ef6cf9a54162b44be6b4081ed54e9b87bc9e262731d8f364 | A6: rename aer to air (binary, prefixes, app_id, tools, env vars, terminfo); con |
| e0b44844b2a5f7dcea6f46b259b6f047c8cabbcf | 82d20568a93360c26c7902aac42657a4a95109c51bdf732351f729ad86ac10e4 | E17 rejected: SSE2 printable scan (ascii +2.9%, sgr/scroll -2.8%/-2.9%); logged |
| 3041ec9328d7ff07a056f9db002bd3ee626329d7 | 5e2a9495b2c8bfa7faf6ebc3825f59b30a261ba8de86b149688a5bddf02aee8c | E18 rejected: SSE2 trim skip regressed ascii -4.6%; what-if probes: history push |
| 878894fe5b508cf1f5df483dd71eed966cca6a13 | 82f87049253492275e5875d32cc128914b79c6f7ef2c4d302262a097404a7921 | Probes P5/P6: throughput bound by history write traffic (1 MiB +9%, 64 MiB -40%) |
| 77a91db0d0af562da89f98bec73e3b9b7f645206 | c25f72efe0dfea900b5fa4f125d8f65eb6c0e87df44d404f69c6605999cd65ad | A6b: rename back to aer (owner request); config falls back to air/ then nt/; rei |
| d2788dc2efb1c0474e2b613dbebb37d5a5e9749b | 424af20e2a0a804911dfbc92eb4c9e01649082b1a9ecef150766ee1f0d5abc7e | ADR-0003 amendment (owner-approved): compact plain-text history lines, copy-out  |
| 17d59c90afd3f5164288286d4df4020161a8dd1d | 1bf7d907f683545ed7d858d29c359ac5464bcdcdab01d71fa2636f859b5b9db6 | layout: tiling presets (columns, rows, grid, main+stack) and auto-tiling split;  |
| d60bf7f4730f246010ae2d4b46eab93d808a397d | f9b0bae3308277bfb9d2af098f85b90bef4133aab81ff578fd68f70e172fc8b3 | E19 rejected as built (push-time detection: ascii -8.9%); E19b write-time plain  |
| 5e0f5cc031f0ea6c2d8b133ea46595f7b730cda6 | 5f465a5905d23f5493406d6203921c32006a4a7027adc6021cebab2e2c4cc5cc | A7: menu sidebar (tabs, pane actions, tiling presets), auto-tiling split and nex |
| 6271dcd992ce6e606c1717ccb6af8a535941e67e | e820b41bb01925b02d46008cfbc6e8556cd02232140c8582e3ff7dd6f941ed52 | B1: design system (aer, Nothing unnecessary): exact dark/light palettes, metrics |
| 4718b3ae72ce335b2c7fe95a0efa7bf5b46b7032 | 23dc4028b33ebbaa3214720fa131c292b7f7cca837b0c8dec354b5dab172d4f7 | B2a: aer app icon in the title bar (36 px premultiplied source, scaled once per  |
| 087ea53e29263a71695ab0d6bce9b7702ec9ef7c | 6ed9e971e3aefd3af58895077f2bb588898f5af506d3915f35273cc1e901a988 | B2: tab drag-reorder, move-tab keys, tab and pane context menus (pointer and key |
| 34eef2fc266f8e56afd09d6c0cbb59868978147e | 4456e90e18587b3fe993893d9de545b647058f265977c4e6b4e1ea1b70f47c64 | B3: Settings as an in-window tab (schema-driven, validated, live apply, comments |
| 7f788f061e1bf9c162b5bd5eb51c5e1915b669e5 | 510c94372b1dac2fe65e07714dbcb1f506577fe2b6a7212d2b2cd4f7ff32b18c | B3 evidence: startup/PSS/size before-after, Settings compiled -Os, design system |
| 8cebc0cba6ae81e4c75ef96ff358ef4aa4d7d8ae | 414aab46dddf70749169cc761b69e20265c5f9f592c16d733354eeae572c203e | B4: focus mode (hide title bar and sidebar; key, sidebar and pane menu); strip s |
| 0f4ea107c1a5a55332976eafc2625262d3bffb7e | b64ae6228befb5f51e30e9925f526c1e844e052d2fdf985d4e07b8ab1a3941ad | Design evidence: dark/light screenshots of Settings, workspace and focus mode |
| de38b7d66e7a9343190057f151c12209a490b594 | 259018bd32e31e9c7c803e038865ff5e02295632f5843c7e00fd8ce4bd4325df | tools/aer-shot.sh: scripted screenshot helper used for design verification |
| 2ab87aee925b11015b715c2b900a48409fc18edd | 5f437231e02743384c450b5e094dedbc7ac116e4455ee4be0b538f6a4897d2ee | B5: review fixes: menu-dismiss release swallowed; field commit on leave reloads, |
| d57e11e3d30e95d00c9c5cf39285a81b502afa0b | d76be43353b396a5f094312ca280c7d9ef76d379ca5e7c8ecf8152116789641b | first commit |
