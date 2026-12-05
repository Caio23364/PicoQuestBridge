# Relatório de Diagnóstico e Limitações — PicoQuestBridge

## Resumo

O PicoQuestBridge foi iterado em várias versões (v0.0.1 → v0.0.6) para corrigir o problema de apps Quest abrindo em **modo 2D (painel virtual 1922×1082)** em vez de **VR imersivo (Display 0)** no Pico Neo 3. A causa raiz foi identificada: o PICO OS decide 2D vs VR lendo o metadata `pvr.app.type=vr` do **manifest do APK**, e a injeção runtime via Xposed não é suficiente em todos os caminhos de lançamento. O lançamento via `am start` com a categoria `com.oculus.intent.category.VR` funciona manualmente (VDS 1×1), mas o PICO OS/appmanager ignora a categoria quando o app é lançado pelo launcher ou pelo próprio gerenciador.

---

## Versões e mudanças

### v0.0.1
- Versionamento inicial (module.prop, build.sh, build.ps1).
- Correção de documentação (README) listando pacotes de escopo do Vector.
- Aviso na aba Debug sobre escopo obrigatório.

### v0.0.2
- `shadowhook_init` movido de `postAppSpecialize` para `preAppSpecialize` (tentativa de mitigar `INIT_LINKER`).
- Alterado modo de `SHADOWHOOK_MODE_UNIQUE` para `SHADOWHOOK_MODE_SHARED`.

### v0.0.3
- Hooks de `getActivityInfo`/`getActivityInfoAsUser` adicionados no `system_server` para injetar metadata em `ActivityInfo`.
- Injeção de `pvr.app.type=vr` em `ActivityInfo.metaData` além de `ApplicationInfo`.

### v0.0.4
- `resolveLauncherComponent` reordenado para preferir categorias VR (`com.oculus.intent.category.VR`, `org.khronos.openxr.intent.category.IMMERSIVE_HMD`) antes de LAUNCHER.

### v0.0.5
- `launchQuestApp` alterado para lançar com `-a android.intent.action.MAIN -c com.oculus.intent.category.VR` (fallback sem categoria).

### v0.0.6
- Hook em `PackageParser` (`parsePackage`, `parseMonolithicPackage`, `parseBaseApk`, `parseBaseApkCommon`) para injetar metadata no pacote parseado (tentativa de persistir metadata).
- `versionCode`/`versionName` atualizados no `build.gradle.kts`.

---

## Testes realizados

1. **Escopo do Vector/LSPosed**: verificado que o módulo `com.picoquest.bridge` estava desabilitado (`enabled=0`) e sem escopo. Adicionados `android`, `system`, `com.picovr.systemext`, etc. ao escopo. Após reboot, `system_server` passou a injetar metadata.
2. **Lançamento manual via ADB**: `am start -a android.intent.action.MAIN -c com.oculus.intent.category.VR -n com.bb.Anemirror/com.unity3d.player.UnityPlayerActivity` resultou em VDS 1×1 (VR) em vez de 1922×1082 (2D).
3. **Lançamento via PicoQuestBridge**: mesmo com categoria VR, o app ainda abriu em 2D (VDS 1922×1082). O PICO OS/appmanager ignora a categoria.
4. **ShadowHook**: `shadowhook_init` falha com `SHADOWHOOK_ERRNO_INIT_LINKER` (12) em todos os testes. Os hooks de `dlopen` não são instalados. O app continua funcionando (falha graciosa), mas os shims nativos não são carregados.
5. **Análise do `systemext.apk`**: extraídos strings e confirmado que o PICO OS lê `pvr.app.type` do metadata do app e usa `handleNewA2DTask`/`isVrApp`/`is2DVrMode` para decidir 2D vs VR. Os métodos são internos e não públicos.

---

## Limitação descoberta

O PICO OS decide 2D vs VR **lendo o metadata `pvr.app.type=vr` do manifest do APK** (como o OVRPort faz ao patchar o APK). A injeção runtime via Xposed (`getApplicationInfo`, `getActivityInfo`, `PackageParser`) não é vista pelo PICO OS em todos os caminhos de lançamento, especialmente quando o app é lançado pelo launcher do PICO OS ou pelo `com.pvr.appmanager`. O lançamento via `am start` com categoria VR funciona manualmente, mas o PICO OS/appmanager força 2D quando não há metadata no manifest.

**Conclusão**: para garantir 100% VR, o metadata precisa estar no **manifest do APK**. O PicoQuestBridge não modifica APKs por design, então não pode garantir VR em todos os cenários via runtime.

---

## Recomendações

1. Usar o **OVRPort** para patchar o manifest do APK do jogo (adicionar `pvr.app.type=vr` e categoria `com.oculus.intent.category.VR`).
2. Ou aceitar que VR abre apenas via `am start` manual com categoria VR (funciona, mas não pelo launcher).
3. Investigar hook de `ActivityManagerService.startActivity` no `system_server` para forçar a categoria VR na Intent (mais invasivo, risco de instabilidade).
4. Investigar classes internas do `systemext` (`isVrApp`, `is2DVrMode`) via decompilação do `systemext.apk` para hook mais direto.

---

## Arquivos gerados

- `PicoQuestBridge-v0.0.6.zip` (módulo Magisk/KernelSU)
- `PicoQuestBridge-v0.0.6.apk` (app gerenciador)