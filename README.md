# CapyUI

Version: 0.29.1-alpha

> **Nota sobre estágio alpha:** nenhum pacote de desktop, camada visual ou aplicativo atingiu versão `1.0` estável ainda — todos permanecem em **fase alpha**. A numeração de pacote usa a série `0.x-alpha` (a tag histórica `v2.29.0` segue imutável), mantendo compatibilidade retroativa da ABI `capy-ui-widget v2.22` e `capy-ui-desktop-session v1`.

---

## 🇧🇷 Português

**CapyUI** é o repositório proprietário do modelo retido de widgets (`org.capyos.ui.widget-core`), da sessão de desktop **Águas do Brasil** (`org.capyos.ui.desktop-session`) e dos aplicativos nativos do CapyOS.

- **Destaques recentes:**
  - **Central de Programas (`software_center.c`):** visual Águas do Brasil (claro/escuro) com aviso multilíngue (PT-BR/EN/ES) informando que listas de softwares confiáveis serão adicionadas em breve.
  - **Editor de Texto (`text_editor.c` + `text_editor_save_dialog.c`):** diálogo **Salvar como...** para arquivos sem diretório (`untitled.txt`), atalhos de pasta, validação e suporte a UTF-8 acentuado e `Ctrl+S`.
  - **Ícones da Área de Trabalho e renomeação:** ícones vetoriais arredondados de pasta/arquivo com rótulos `Noto Sans` legíveis, validação de nomes e `inline_prompt` adaptado ao tema.
  - **Teclado ABNT2 e acessibilidade:** decodificação CSI sem colisão com acentos (`á`, `é`, `ç`, `Ç`, `ã`, `ô`, `ê`), `Alt+Tab`, `Alt+F4`, `Ctrl+S` e navegação por teclado.
  - **Troca de papel de parede (`settings_aguas.c`, `desktop_icons_context.c`, `file_manager_dnd.c`):** cartões `Igarapé`, `Vazante` e `Buriti`, botão **Escolher imagem...** para PNG/JPG/BMP do VFS e atalhos nos menus de contexto da Área de Trabalho e do Gerenciador de Arquivos.
  - **Encerramento limpo de aplicativos (`desktop_runtime.c`):** colheita imediata de processos órfãos ao fechar janelas ring-3, garantindo ausência de persistência em Tarefas/Contêineres após ciclos repetidos de abertura e fechamento.
  - **Dock contínuo:** `DOCK_GAP=12` com ampliação suave ao percorrer os vãos.

## 🇺🇸 English

**CapyUI** owns the portable retained widget model (`org.capyos.ui.widget-core`), the **Águas do Brasil** desktop session (`org.capyos.ui.desktop-session`), and built-in desktop apps for CapyOS. All desktop, visual, and app packages remain in **alpha stage** (historical `v2.x` tags track `capy-ui-widget v2.22` ABI evolution and pinned refs in `release_siblings.env`).

## 🇪🇸 Español

**CapyUI** gestiona el modelo portátil de widgets (`org.capyos.ui.widget-core`), la sesión de escritorio **Águas do Brasil** (`org.capyos.ui.desktop-session`) y las aplicaciones integradas de CapyOS. Todos los componentes visuales, de escritorio y aplicaciones permanecen en **fase alpha** (las etiquetas históricas `v2.x` rastrean la evolución ABI `capy-ui-widget v2.22`).

---

## Capturas / Screenshots

Veja capturas reais em [`../CapyOS/docs/screenshots/CapyUI/aguas-2.0/`](../CapyOS/docs/screenshots/CapyUI/aguas-2.0/) (`desktop-aguas.png`, `context-menu-aguas.png`, `dock-hover-gap.png`, `capyai-action.png`, `media-player-multiapp.png`).

## Referências Cross-Repo / Cross-Repo References

- [`docs/compatibility.md`](docs/compatibility.md)
- [`../CapyOS/docs/reference/integration/compatibility-matrix.md`](../CapyOS/docs/reference/integration/compatibility-matrix.md)
- [`../CapyOS/docs/reference/integration/capypkg-publisher-manifest-format.md`](../CapyOS/docs/reference/integration/capypkg-publisher-manifest-format.md)

## Validação & Empacotamento / Validation & Packaging

```sh
make validate
make lint-desktop-session CAPYOS_INCLUDE=../CapyOS/include
make package
```

`make package` gera em `build/capypkg/`: `org.capyos.ui.widget-core.{bin,manifest}`, `org.capyos.ui.desktop-session.{bin,manifest}` e `modules-index.txt`.
