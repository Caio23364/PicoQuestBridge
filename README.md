# PicoQuestBridge

Camada de compatibilidade em tempo de execução (*Runtime Compatibility Layer*) para executar APKs originais do **Meta Quest 1/2** nativamente no **Pico Neo 3** (Snapdragon XR2, Android 10/12, PICO OS) **sem descompilar, modificar ou re-assinar os APKs**.

## Arquitetura Híbrida (Vector/Xposed + Zygisk)

1. **Camada Java/ART via Vector / LSPosed (`app/src/main/java/com/picoquest/bridge/xposed/`)**:
   - Embutida no próprio `PicoQuestBridge.apk` (`xposedmodule=true`, `xposedminversion=93`).
   - **Device Spoofing:** Altera `android.os.Build` (`Quest 2 / hollywood` ou `Quest 1 / monterey`) e intercepta `android.os.SystemProperties.get`.
   - **PackageManager & VR Metadata:** Injeta `com.oculus.supportedDevices`, `com.oculus.vr.focusaware`, `pvr.app.type=vr`, `pvr.display.orientation=180` e `enable_cpt=1` em `ApplicationPackageManager.getApplicationInfo`/`getActivityInfo`/`getPackageInfo` e, no `system_server` + serviços do shell PICO (`com.picovr.systemext`, `com.picoxr.xrshell`, `com.pvr.vrshell`, `com.pvr.appmanager`), em `PackageManagerService`, garantindo lançamento em VR nativo (Display 0) em vez de painel 2D. Também emula `com.oculus.horizon`.
   - **Oculus Platform / Entitlement Bypass:** Intercepta `com.oculus.platform.*` retornando entitlement válido e usuário local.
2. **Camada Nativa C++20 via Zygisk (`native/`)**:
   - Puramente nativa (ShadowHook inline hook linkado estaticamente, zero dependência externa e `uid < 10000` sempre ignorado para evitar bootloop).
   - **Inline hooking** em `dlopen`/`android_dlopen_ext` (não altera PLT/GOT, evitando o `SIGSEGV` em `lsplt::v2::CommitHook()` do Zygisk que o ByteHook causava).
   - Shims `libpqb_*.so` instalados em `/system/lib64` via overlay Magisk (`u:object_r:system_lib_file:s0`, `0644`) para ficarem no namespace público do linker.
   - Usa **Zygisk Companion** (`REGISTER_ZYGISK_COMPANION`) para leitura de configuração (em `preAppSpecialize`, mantida em memória) e gravação de logs imune a SELinux em `/data/local/tmp/pico_quest_bridge/` (traversável por `untrusted_app`).
   - Redireciona `libovrplatformloader.so` -> `libpqb_ovrplatform.so`, `libopenxr_loader.so` -> `libpqb_ovrport_openxr.so` (loader OVRPort) e `libvrapi.so` -> `libpico_vrapi_shim.so` (`libpxr_api.so`).
   - **Hooks OpenXR inline no loader OVRPort** (`native/openxr_layer/`): interceptam `xrSuggestInteractionProfileBindings` (troca grip <-> trigger) e `xrLocateSpace` (offsets de rotação/posição dos controles), instalados via `shadowhook_register_dl_init_callback`. O loader OVRPort já traduz `/interaction_profiles/oculus/touch_controller` para `/interaction_profiles/bytedance/pico_neo3_controller`; os hooks apenas complementam o que ele não faz.
3. **Aplicativo Gerenciador (`app/`)**:
   - Jetpack Compose + Material 3 compacto para janela 2D do PICO OS, com badges de status para **Zygisk** e **Vector**, barras de rolagem visíveis e gravação de logs em `.txt` local (`/sdcard/Download/PicoQuestBridge_log.txt`) com chave **ON/OFF**.

## Instalação no Pico Neo 3

1. Instale **Magisk** (com Zygisk) ou **KernelSU** (com ZygiskNext) + **Vector / LSPosed**.
2. Instale `PicoQuestBridge-v1.0.0.zip` no Magisk/KernelSU e reinicie o headset.
3. Caso o app gerenciador ainda não apareça após o boot, instale `PicoQuestBridge-v1.0.0.apk` manualmente.
4. Abra o **Vector / LSPosed**, ative o módulo **PicoQuestBridge** e marque no escopo (obrigatório para lançamento em VR):
   - `android` (system_server — decide 2D vs VR);
   - `com.picovr.systemext`;
   - `com.picoxr.xrshell`;
   - `com.pvr.vrshell`;
   - `com.pvr.appmanager`;
   - `com.picoquest.bridge` (para o badge **Vector ON** no gerenciador);
   - Cada jogo Meta Quest que você deseja executar.
5. Abra o **PicoQuestBridge**, ative o switch do jogo, configure o perfil de spoofing/controles e clique em **Abrir em VR**.

## Toggle Reversivel (ON/OFF)

Toda a bridge pode ser desligada sem remover nada e sem reiniciar o headset:

- **Switch "Bridge ATIVA"** na tela principal: liga/desliga o kill-switch global.
- **Como funciona:** grava (`OFF`) ou remove (`ON`) `/data/local/tmp/pico_quest_bridge/disable`.
  - Camada nativa: o companion Zygisk recusa a config e o modulo faz `DLCLOSE_MODULE_LIBRARY`, entao **nenhum hook** e instalado no processo do jogo.
  - Camada Java: `PicoQuestXposedEntry` retorna imediatamente em `handleLoadPackage` e `enabledPackagesCached()` devolve conjunto vazio, entao nem `system_server` nem o shell PICO recebem injecao.
- **Reversivel e nao-destrutivo:** nada e aplicado permanentemente. Os `.so` vivem em overlay do Magisk e desaparecem ao remover o modulo; o estado padrao e "ATIVA".
- Kill-switch manual por ADB (equivalente):
  ```bash
  adb shell su -c "touch /data/local/tmp/pico_quest_bridge/disable"   # desliga
  adb shell su -c "rm -f /data/local/tmp/pico_quest_bridge/disable"   # religa
  ```

## Depuracao

- A aba **Debug** mostra logs unificados (Zygisk + Vector/Xposed) em tempo real e permite ligar/desligar a gravacao continua em `/sdcard/Download/PicoQuestBridge_log.txt`.

## Build

Windows (Gradle 9.2.0 + NDK 26, sem WSL):

```powershell
.\build.ps1
```

Linux/WSL:

```bash
./build.sh
```

Ambos produzem `PicoQuestBridge-v1.0.0.zip` e `PicoQuestBridge-v1.0.0.apk` na raiz.

As bibliotecas de runtime do **OVRPort** (`libopenxr_loader*`, `libovrplatformloader*`,
`libOVRPlugin.so`, `libpxrplatformloader.so`) não são versionadas neste repositório —
são artefatos de build do projeto [ovrport/app](https://github.com/ovrport/app).
O `build.sh` baixa automaticamente o `libraries.zip` da versão estável
(`OVRPORT_VERSION`, padrão `3.3.0`) do índice oficial
(`https://ovrp.crx.moe/api/v1/releases/index`) para `.ovrport-cache/`.

Para usar um conjunto local já extraído:

```bash
OVRPORT_LIBS=/caminho/para/libraries/lib/arm64-v8a ./build.sh
```
