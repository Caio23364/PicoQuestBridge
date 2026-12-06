# AGENTS.md — PicoQuestBridge

## 1. Objetivo do Projeto

O **PicoQuestBridge** é uma camada de compatibilidade em tempo de execução (*Runtime Compatibility Layer*) projetada para executar APKs originais do **Meta Quest 1/2** nativamente no **Pico Neo 3** (Snapdragon XR2, `arm64-v8a`, Android 10/12, PICO OS) **sem descompilar, modificar ou re-assinar os APKs**.

O projeto combina interceptação em nível Java/ART (via **Vector / LSPosed**) com interceptação nativa em C++20 (via **Zygisk**), gerenciados por um aplicativo Android em **Kotlin + Jetpack Compose** e empacotados em um módulo flashável para **Magisk / KernelSU** (`PicoQuestBridge-v1.0.0.zip`).

---

## 2. Arquitetura Geral

As responsabilidades são divididas estritamente em três camadas:

1. **Camada Java/ART (Módulo Xposed no Vector/LSPosed):**
   - Injeta metadados de VR do PICO OS (`pvr.app.type = "vr"`) nos serviços de sistema (`android`, `com.picovr.systemext`, `com.picoxr.xrshell`, `com.pvr.vrshell`) para impedir que o sistema abra jogos Quest como janelas 2D virtuais.
   - Faz spoofing de dispositivo (`android.os.Build` -> Quest 2 `hollywood` ou Quest 1 `monterey`) e de metadados do `PackageManager`.
   - Intercepta chamadas Java do `OculusPlatformSDK` para bypass de *Entitlement Checks* e serviços ausentes da Meta (`com.oculus.horizon`).
2. **Camada Nativa (Módulo Zygisk em C++20 / NDK):**
   - Atua exclusivamente nos processos de jogos habilitados na configuração (descarregando imediatamente via `DLCLOSE_MODULE_LIBRARY` nos demais processos).
   - Faz *inline hook* em `dlopen` e `android_dlopen_ext` usando **ShadowHook** para redirecionar dinamicamente bibliotecas proprietárias da Meta (`libovrplatformloader.so`, `libopenxr_loader.so`, `libvrapi.so`) para os *shims* e *layers* compatíveis com o runtime da Pico (`libopenxr_pico.so` / `libpxr_api.so`).
3. **Aplicativo Gerenciador (Kotlin + Jetpack Compose / Material 3):**
   - Detecta APKs Quest instalados, gerencia a lista de pacotes ativos e perfis individuais por jogo (spoofing, offsets de controle, taxa de atualização e flags OpenXR).
   - Sincroniza configurações via root (`su -c`) e exibe logs unificados de diagnóstico em tempo real.

---

## 3. Estrutura do Repositório e Função de Cada Parte

### Raiz e Build
- `build.sh`: Script principal (Linux/WSL) que compila as bibliotecas nativas via CMake/NDK (`arm64-v8a`), gera o APK Compose/Xposed via Gradle e empacota o módulo flashável `PicoQuestBridge-v1.0.0.zip`.
- `build.ps1`: Equivalente para Windows (sem WSL), usando o NDK + Gradle do SDK local. Usa `tools/patch_soname.py` (LIEF) e `tools/make_zip.py` no lugar de `patchelf`/`zip`.
- `build.gradle.kts`, `settings.gradle.kts`, `gradle.properties`: Configuração global do projeto Android/Gradle.

### Camada Nativa (`native/`)
- `native/CMakeLists.txt`: Define os alvos de compilação NDK (`arm64-v8a`), vincula o **ShadowHook** e gera os binários `.so`.
- `native/zygisk/`:
  - `main.cpp` e `zygisk.hpp`: Ponto de entrada da API Zygisk v4 (`preAppSpecialize` / `postAppSpecialize`), leitura da configuração do pacote e ativação condicional dos hooks.
  - `dlopen_hook.cpp` e `dlopen_hook.hpp`: Hooks *inline* em `dlopen` e `android_dlopen_ext` que interceptam as libs da Meta e redirecionam para o diretório de *shims*.
- `native/ovr_shim/`: removido. A camada `ovr_*` passou a ser fornecida pelos binários oficiais do OVRPort (`libovrplatformloader*.so`), bem mais completos que o shim local anterior, que era órfão (nunca carregado).
- `native/openxr_layer/`:
  - `openxr_layer.cpp` / `openxr_hooks.hpp`: hooks *inline* (ShadowHook) nas exportações do loader OVRPort (`xrSuggestInteractionProfileBindings` para troca grip/trigger e `xrLocateSpace` para offsets de rotação/posição dos controles). São compilados **dentro** do módulo Zygisk e instalados via `shadowhook_register_dl_init_callback`, ativando apenas quando `libopenxr_loader.so` é mapeado. O loader OVRPort já traduz o interaction profile Oculus -> bytedance; estes hooks apenas complementam.
- `native/vrapi_shim/`:
  - `vrapi_shim.c`, `libpxr_api.so`, `Headers/`: Tradutor de chamadas legadas do Oculus Mobile SDK (`libvrapi.so`) para a API nativa `pxr_*` do Pico Neo 3.
- `native/common/`:
  - `config.cpp` / `config.hpp`: Parser da configuração JSON por pacote.
  - `logger.cpp` / `logger.hpp`: Escrita estruturada no `logcat` (tag `PicoQuestBridge`) e em arquivos de log compartilhados.

### Aplicativo Android e Módulo Xposed (`app/`)
- `app/build.gradle.kts`: Dependências do Jetpack Compose, Material 3, Kotlinx Serialization e `compileOnly("de.robv.android.xposed:api:82")`.
- `app/src/main/AndroidManifest.xml` e `app/src/main/res/values/arrays.xml`: Declaração do app gerenciador, meta-tags Xposed (`xposedmodule`, `xposedminversion`, `xposedscope`) e escopo padrão do Vector.
- `app/src/main/assets/xposed_init`: Registra a classe de entrada do módulo Xposed (`com.picoquest.bridge.xposed.PicoQuestXposedEntry`).
- `app/src/main/jniLibs/arm64-v8a/`: Bibliotecas nativas *shim* e runtimes de suporte empacotados no APK (`libpico_vrapi_shim.so`, `libpxr_api.so`, `libpqb_openxr_pico.so`, `libpqb_ovrplatform*.so`, `libpqb_ovrplugin.so`, `libpqb_ovrport_openxr.so`, `libpqb_pxrplatform.so`).
- `app/src/main/java/com/picoquest/bridge/`:
  - `MainActivity.kt`: Ponto de entrada da UI Compose e navegação principal.
  - `data/Models.kt`: Modelos de dados serializáveis (configuração por jogo, perfis de spoofing, estado do sistema).
  - `data/RootBridge.kt`: Execução de comandos `su -c` para persistir configurações, ajustar permissões/SELinux, ler logs e lançar atividades VR.
  - `xposed/PicoQuestXposedEntry.kt`: Implementação de `IXposedHookLoadPackage` para injeção de `pvr.app.type=vr` nos serviços do PICO OS, spoofing de `Build`/`PackageManager` e bypass de `OculusPlatformSDK`.
  - `xposed/XposedConfigReader.kt`: Leitura das configurações compartilhadas dentro dos processos interceptados pelo Vector.
  - `xposed/XposedStatus.kt`: Indicador de ativação do módulo Xposed verificado pela UI.
  - `ui/screens/AppListScreen.kt`: Listagem de APKs instalados (com detecção de binários Quest), switch de ativação e botão de lançamento.
  - `ui/screens/GameConfigSheet.kt`: Configuração granular por jogo (perfil de spoofing, sliders de offset de controles, toggles OpenXR).
  - `ui/screens/DiagnosticsScreen.kt`: Status do Zygisk/Vector/Root e visualizador de logs filtrável.
  - `ui/components/Scrollbar.kt` e `ui/theme/Theme.kt`: Componentes reutilizáveis e tema escuro otimizado para leitura em telas VR / janela 2D.

### Empacotamento Magisk / KernelSU (`magisk/`)
- `module.prop`: Metadados do módulo.
- `customize.sh`: Regras de instalação e validação de arquitetura (`arm64-v8a`).
- `post-fs-data.sh` e `service.sh`: Criação dos diretórios compartilhados no boot, definição de permissões (`0777`) e aplicação de contexto SELinux (`u:object_r:system_file:s0`).
- `META-INF/com/google/android/`: Scripts padrão de flash do Magisk/KernelSU.

---

## 4. Fluxo de Execução de um App Quest

1. O usuário ativa o jogo no **PicoQuestBridge** e garante que `android`, `com.picovr.systemext` e o pacote do jogo estão marcados no escopo do **Vector**.
2. Ao lançar o jogo, `android` e `com.picovr.systemext` consultam o `ApplicationInfo.metaData` do pacote; o hook Xposed injeta `pvr.app.type = "vr"`, fazendo o PICO OS iniciar o processo no Display VR nativo em vez de criar um painel 2D (`createVirtualDisplay 1922x1082`).
3. Durante a criação do processo no Zygote, o módulo **Zygisk** lê a configuração em `preAppSpecialize`. Se o pacote estiver ativo, instala os *inline hooks* via **ShadowHook** em `dlopen` / `android_dlopen_ext`.
4. O **Vector** carrega `PicoQuestXposedEntry` no processo do jogo, aplicando spoofing de `Build` e bypass de *Entitlement*.
5. Quando a engine do jogo (Unity/Unreal/Nativa) chama `dlopen` para `libovrplatformloader.so`, `libopenxr_loader.so` ou `libvrapi.so`, o hook redireciona para os respectivos *shims* compatíveis com o Pico Neo 3.

---

## 5. Invariantes Críticos e Restrições (NÃO QUEBRAR)

- **NUNCA use ByteHook (`bytehook_hook_all`) no Zygisk:** Alterar tabelas PLT/GOT durante `postAppSpecialize` entra em conflito direto com `lsplt::v2::CommitHook()` dentro de `/system/lib64/libzygisk.so` (chamado em `new_pthread_attr_destroy`), causando `SIGSEGV` imediato antes de o app anexar. Utilize exclusivamente **ShadowHook** (inline hook direto em `dlopen` / `android_dlopen_ext`), passando direto (`SHADOWHOOK_CALL_PREV`) para libs de sistema/Zygisk/LSPosed/ART.
- **NUNCA dependa de `/data/adb/` para acesso por processos não-root:** O diretório `/data/adb/` possui permissão `0700` e contexto `u:object_r:adb_data_file:s0`. Processos `untrusted_app` e hooks Xposed dentro do jogo recebem `Permission denied` ao tentar atravessá-lo.
  - Configurações e logs acessíveis por jogos e Xposed devem residir em `/data/local/tmp/pico_quest_bridge/` (com `chmod -R 0777` e `chcon -R u:object_r:system_file:s0` aplicados em `post-fs-data.sh` / `service.sh` e `RootBridge.kt`).
  - Bibliotecas `.so` carregadas via `dlopen` redirecionado devem vir de um caminho legível e executável pelo namespace do app (`/system/lib64/` via overlay Magisk ou o `nativeLibraryDir` do APK em `/data/app/.../lib/arm64`).
- **Modo VR Obrigatório no PICO OS:** Sem injetar `pvr.app.type = "vr"` nos processos `android` e `com.picovr.systemext`, o PICO OS trata o APK Quest como app 2D (`VDM handleNewA2DTask`).
- **Lançamento de Intents Quest:** Nem todo APK Quest declara `android.intent.category.LAUNCHER`; resolva também `com.oculus.intent.category.VR` e mantenha fallback para `UnityPlayerActivity` ou primeira Activity exportada.
- **Toggle Reversível:** O switch "Bridge ATIVA" da UI grava/remove `/data/local/tmp/pico_quest_bridge/disable`. Esse único arquivo é o kill-switch global: o companion Zygisk recusa a config (o módulo faz `DLCLOSE_MODULE_LIBRARY`, sem instalar hooks) e `PicoQuestXposedEntry`/`enabledPackagesCached()` retornam sem injetar. Não há alteração permanente no sistema — os `.so` ficam em overlay do Magisk e desaparecem com o módulo.
- **OpenXR não tem API Layer aqui:** O loader do OVRPort substitui o loader Khronos e não exporta `xrCreateApiLayerInstance`, logo nenhuma API Layer é carregada. Recursos de OpenXR devem ser implementados como hooks *inline* nas exportações do loader (`native/openxr_layer/`), nunca como layer.
- **`/system/etc/public.libraries.txt` (Android 10, `classloader-namespace`, isolamento `libpqb_*` e trava anti-bootloop 32-bit):** o linker Bionic bloqueia o carregamento de `.so` em `/system/lib64/` dentro de `classloader-namespace` se o basename e o `DT_SONAME` não constarem em `/system/etc/public.libraries.txt`. **CRÍTICO 1 (32-bit Zygote e upgrades):** `libnativeloader.so` é executado tanto pelo `zygote64` quanto pelo `zygote` (32-bit `app_process32`), faz preload obrigatório de toda entrada sem sufixo de bitness, e suporta exclusivamente o sufixo ` 64` ou ` 32` (`nopreload` NÃO existe no Android 10). Toda biblioteca 64-bit-only DEVE usar `<lib>.so 64`, preferindo o mirror do Magisk (`/sbin/.magisk/mirror/...`) e removendo entradas antigas (`grep -vE '^(libpqb_[^[:space:]]+|libpico_vrapi_shim\.so|libpico_openxr_layer\.so|libpxr_api\.so)([[:space:]]|$)'`, NUNCA `awk`) antes de re-adicionar apenas os `.so` presentes em `$MODPATH/system/lib64/`, validando `grep -qxF "libc.so"`. **CRÍTICO 2 (NUNCA expor `libpxr_api.so` em `/system/lib64/` ou `public.libraries.txt`):** apps do sistema Pico (`com.pvr.vrshell`, `com.pico.developerhubservice`) carregam sua própria `libpxr_api.so` empacotada no APK; expor `libpxr_api.so` no namespace público sequestra o `dlopen` desses processos e faz `com.pvr.vrshell` crashar em loop (`m_UnityInterfaces` / `Pxr_getMainClientInfo`). Nossa cópia DEVE se chamar `libpqb_pxr_api.so` (`DT_SONAME = libpqb_pxr_api.so`) e `libpico_vrapi_shim.so` deve ter `DT_NEEDED = libpqb_pxr_api.so`. Permissões: `0644` + `u:object_r:system_file:s0` em `public.libraries.txt` e `0644` + `u:object_r:system_lib_file:s0` nas `.so`. Cada `libpqb_*.so` DEVE ter `DT_SONAME` idêntico ao nome do arquivo e `DT_NEEDED` entre shims apontando para o nome `libpqb_*.so` correspondente (`tools/patch_soname.py`).
- **Isolamento de Linker Namespace e `RTLD_LOCAL` em `native/zygisk/dlopen_hook.cpp`:** o preload executa via `std::call_once` uma única vez por processo e carrega cada shim com `(flags & ~RTLD_GLOBAL) | RTLD_LOCAL` via nome público (`orig_dlopen("libpqb_xxx.so", load_flags)` com fallback para `/system/lib64/` e FD) — NUNCA usar `RTLD_GLOBAL`, pois vários shims exportam `JNI_OnLoad` e símbolos `xr*` que poluem a tabela global. **CRÍTICO (caller namespace forwarding):** para toda chamada pass-through não redirecionada (ex: `libunity.so` chamando `dlopen(".../libUnityOpenXR.so")` após `System.load`), `hook_dlopen` e `hook_android_dlopen_ext` DEVEM capturar `const void* caller = __builtin_return_address(0)` e encaminhar para `__loader_dlopen` / `__loader_android_dlopen_ext` (resolvidos via `dlsym(RTLD_DEFAULT, ...)`). Sem encaminhar `caller`, o Bionic usa o namespace `(default)` do módulo Zygisk e carrega uma segunda cópia duplicada de `libUnityOpenXR.so` sem `JNI_OnLoad` (`g_jniEnv == NULL`, crash `SIGSEGV` em `XRSDKPreInit`). Um patcher ELF64 PLT/GOT (`dl_iterate_phdr`) intercepta `dlopen`/`android_dlopen_ext` dentro de `libunity.so`, `libmain.so`, `libil2cpp.so`, `libUnityOpenXR.so`, `libOVRPlugin.so`, `libUE4.so`, `libUnreal.so` e dos próprios shims OVRPort (`libpqb_ovrport_openxr.so`, `libpqb_ovrplatform.so`, `libpqb_ovrplugin.so`).
- **Decisão 2D vs VR no PICO OS (engenharia reversa de `_refs/services.jar` e `_refs/systemext.apk`):**
  - Em `services.jar` (`android` / `system_server`): `com.android.server.wm.ExtActivityStartControllerImpl.calculateDisplayId(ActivityRecord, TaskRecord, ActivityOptions, LaunchParamsController$LaunchParams)` checa `ActivityRecord.info.getExt().isVrActivity()` (`android.content.pm.IExtActivityInfo`); se `false`, chama `com.android.server.wm.SystemExt.requestCreateVirtualDisplay(ActivityRecord, ActivityRecord)` (transação Binder `0x61a82` para o `com.picovr.systemext`) criando Virtual Display 2D (`1922x1082`). `ExtActivityStartControllerImpl.onWindowProcessControllerInit(WindowProcessController)` checa `IExtApplicationInfo.isVrApp()` (`ApplicationInfoSmtBase.isVrApp`), e `ExtPackageManagerServiceImpl.getActivityInfoInternal` usa `pvr.app.type`, `com.picovr.type` e `IExtActivityInfo.setVrActivity(1)`. `PicoQuestXposedEntry` hooka `PackageParser`, `PackageManagerService`/`ComputerEngine`, `ExtActivityStartControllerImpl.calculateDisplayId` (forçando `mPreferredDisplayId = 0` e retornando antes de `requestCreateVirtualDisplay`), `ExtActivityStartControllerImpl.onWindowProcessControllerInit`, e `SystemExt.requestCreateVirtualDisplay` (retornando `0` para pacotes habilitados).
  - Em `systemext.apk` (`com.picovr.systemext`): `com.bytedance.nativeshell.appmanager.ActivityStarterControl.handleStartActivityInner(Intent, ActivityInfo, ActivityInfo, int, int, String, long)` recebe `targetActivityInfo` em `args[1]` (e `sourceActivityInfo` em `args[2]`), chama `AppManagerUtils.isVrActivity(ActivityInfo)` e retorna `0` para quick-allow (`1` = intercept/disallow, `2` = delay/`checkAppSwitchAllowed`); `AppManagerUtils.isVrApp(ApplicationInfo)` reflete `ApplicationInfo.getExt().isVrApp()`; `AppManagerUtils.isNearPanel(ActivityInfo)` classifica painéis 2D próximos; `AppManagerInternal.handleNewA2DTask(Parcel, Parcel)` lê o `ActivityInfo` do `Parcel` e instancia `AppRecord.obtain(Context, ActivityInfo)` para criar o Virtual Display 2D; `com.pvr.common.AppUtils.getStartMode` (3 sobrecargas) decide `"vr"` vs `"2d"` a partir de `pvr.app.type`/`com.picovr.type` e `queryIntentActivities`; `com.pvr.vrdisplay.until.PvrDisplayUntil.is2DVrMode(Context)` e `topActivityIsVrApp(Context)` consultam o modo VR/2D. `PicoQuestXposedEntry` hooka todos esses pontos (`isVrApp -> true`, `isVrActivity -> true`, `isNearPanel -> false`, `AppUtils.getStartMode -> "vr"`, `handleStartActivityInner -> 0` checando `args[1]`, `handleNewA2DTask -> reply 0`, `AppRecord.obtain -> null`, `is2DVrMode -> false`, `topActivityIsVrApp -> true`, além de `resolveActivity`/`queryIntentActivities`).
- **Config à prova de SELinux no `system_server`:** `XposedConfigReader` mantém instância em cache de `XSharedPreferences("com.picoquest.bridge", "pqb_prefs")` (com `hasFileChanged()`/`reload()`), gravada via `MODE_WORLD_READABLE` em `RootBridge.syncXposedPrefs` / `saveConfigs`, com fallback em cascata para `/data/local/tmp/pico_quest_bridge/enabled_packages.json` e `/data/adb/pico_quest_bridge/enabled_packages.json`, logando a fonte lida.
- **Helpers Java da Pico (`pico_quest_helpers.dex`):** `tools/helpers_src` (`com.pico.xr.openxr_runtime.DriverLoader` com delegação dinâmica via `PathClassLoader` boot-parented para o pacote de sistema `com.pico.xr.openxr_runtime` para `loadXrRuntime(int)` e `getProcAddr(String)`, além de `com.pico.picoopenxr.ipc.Client`) é compilado por `tools/build_helpers.py` (`javac` + `d8`) em `system/framework/pico_quest_helpers.dex` (`0644`, `u:object_r:system_file:s0`) e injetado no `ClassLoader` do jogo por `PicoQuestXposedEntry.injectHelperDex` antes do `onCreate` da `UnityPlayerActivity` (`[Xposed][DexInject]`).

---

## 6. Comandos de Build, Validação e Debug

- **Build completo:**
  ```bash
  ./build.sh
  ```
- **Verificar símbolos indefinidos nas bibliotecas compiladas:**
  ```bash
  $ANDROID_NDK_HOME/toolchains/llvm/prebuilt/*/bin/llvm-nm -D -u <arquivo.so>
  ```
- **Monitorar logs no Pico Neo 3 filtrando spam do sistema:**
  ```bash
  adb logcat -c
  adb logcat Default:S Stationservice:S TeaLog:S *:I | grep -iE "PicoQuestBridge|zygisk|xposed|lsposed|openxr|vrapi|ovr|fatal|sigsegv|dlopen"
  ```

---

## 7. Convenções de Desenvolvimento para Agentes

- Escreva sempre arquivos completos e prontos para compilação; não deixe `TODO`s, placeholders ou funções vazias.
- Padronize todas as mensagens de diagnóstico com a tag `PicoQuestBridge` no `logcat`.
- Sempre que alterar código nativo ou Kotlin, execute `./build.sh` e corrija todos os erros de compilação/linker antes de concluir a tarefa.
- Utilize repositórios de referência clonados em `refs/` apenas como base técnica para portar implementações reais (não os empacote no `.zip` final).