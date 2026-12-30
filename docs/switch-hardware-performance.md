# Desempenho no Switch físico

[Índice da documentação](README.md) · [Arquitetura do Switch](switch-target-architecture.md) · [Plano de renderização](plans/gs-independent-rendering.md)

## Estado em 30 de dezembro de 2026

As capturas abaixo são anteriores ao renderizador na GPU e servem de referência para comparar: o rasterizador por software limitava o console a menos de 9 quadros novos por segundo. O renderizador atual, as medições no PC e no emulador e o que falta estão em [specs/gs-gles-backend/plan.md](specs/gs-gles-backend/plan.md).

Para medir, use `AOE2_LOG_FPS=1` em `runtime.ini` (`AOE2_OVERLAY=1` mostra as taxas na tela) e leia as linhas `[gs-gles]` do log em `sdmc:/switch/aoe2/logs`:

| Campo | Esperado |
| --- | --- |
| `flips` | Quadros novos do jogo por segundo. A meta é 25 ou mais por 60 s em partida. |
| `copies`, `readback`, `cpu_prims`, `slow_updates` | Próximos de zero. |
| `vblank` | 50. Abaixo disso, a CPU ou a GPU não acompanha. |
| `[aoe2-switch] CPU clock ... actual=` | 1785 MHz e `rc=0x0`. |

Chaves de diagnóstico: `AOE2_SWITCH_CPU_MHZ` (0 mantém o clock do sistema), `PS2X_SWITCH_GLES=1`, `PS2X_GS_GLES_BARRIER=0`, `PS2X_GS_GLES_STREAM=0` e `PS2X_GS_BACKEND=cpu`.

### Primeira medição do renderizador na GPU no console

Em 30 de dezembro de 2026, com o agente USB do nx-devlink ativo e capturas de tela durante a sessão. NRO com SHA-256 `9f9debda…198c`, log `aoe2-1798648904-0.log`, uma partida de Random Map. O clock pedido de 1785 MHz foi aceito (`rc=0x0`). Do lançamento ao primeiro menu passaram cerca de 10 s.

| Trecho | Segundos | Quadros novos/s: média | Mínimo | `step_ms` médio | `uploads`/s |
| --- | ---: | ---: | ---: | ---: | ---: |
| Partida, nada selecionado | 34 | 49,5 | 46,9 | 11,2 | 1.206 |
| Partida, prédio selecionado | 140 | 16,7 | 3,0 | 42,5 | 2.358 |

A thread de apresentação saturava com o prédio selecionado. O custo acompanhava o número de atualizações de textura (cerca de 0,25 ms cada), não o de desenhos: no driver do Switch, cada `glTexSubImage2D` a partir da memória aloca, mapeia e libera um buffer. A correção está descrita em [specs/gs-gles-backend/plan.md](specs/gs-gles-backend/plan.md#texture-updates-on-the-switch-driver).

### Segunda medição, com as texturas atualizadas por um anel

No mesmo dia, em modo portátil e com o mesmo clock, com 150 s sem capturas de tela (só o analógico foi movido). NRO com SHA-256 `0ca399bf…7139`, log `aoe2-1798660456-0.log`, outra partida de Random Map, câmera parada sobre a cidade.

| Trecho | Segundos | Quadros novos/s: média | Mínimo | `step_ms` médio | `uploads`/s |
| --- | ---: | ---: | ---: | ---: | ---: |
| Partida, prédio selecionado | 158 | 50,0 | 48,0 | 7,7 | cerca de 2.550 |
| Regicide, 12 unidades, prédio selecionado, rolando o mapa | 132 | 49,9 | 47,9 | 5,7 | 246 a 3.497 |

`slow_updates` ficou em 0. Isso cumpre o critério de pelo menos 25 quadros novos por segundo durante 60 s nesses cenários. A linha de Regicide vem de outra sessão da mesma build (log `aoe2-1798661777-0.log`), sem capturas durante a rolagem. Ainda sem medição no console: partida longa, exércitos grandes e modo dock.

Defeito visual em aberto: ao rolar o mapa sobre área inexplorada, a última coluna de pixels à direita guarda restos da imagem anterior, e pontos brancos ficam na borda do minimapa. A coluna foi reproduzida e gravada no PC: os rasterizadores da CPU e da GPU mostram os mesmos pixels, e os quadros que o jogo desenha cobrem a coluna inteira. O erro não vem, portanto, do renderizador na GPU. A hipótese é que o próprio jogo não limpa essa coluna da superfície do mapa; falta confirmar nos dados enviados e no original. Os pontos do minimapa ainda não foram investigados.

### Enviar a build e ler o log sem MTP

Siga o guia do repositório vizinho nx-devlink, `../nx-devlink/docs/sphaira-ftp.md` (servidor FTP do sphaira). Para este port:

- Pasta remota: `/switch/aoe2`. NRO: `aoe2_game.nro`.
- Log: o `aoe2-<época>-<n>.log` mais recente em `/switch/aoe2/logs`. Cada lançamento cria um arquivo novo e nenhum é apagado.
- O FTP só responde com o sphaira na tela, portanto feche o jogo antes de ler o log.

## Captura de 2 de dezembro de 2026

O registro principal, `aoe2-1796226482-0.log`, tem 305.706 bytes e SHA-256 `4c058c7971ed384fa3e3d6d6c012a92478666e3b0d39eb2276badda8d4707684`. O horário codificado no nome corresponde a 12:48:02 UTC−03. A cópia via MTP foi verificada byte a byte. O arquivo e os três registros anteriores estão no diretório local ignorado `build/switch-menu-perf/console-logs-20261202-172351/`.

A sessão registra `present-timing v1`, sem `distinct_guest` nem identificação verificável do NRO. Portanto, esta captura serve como referência do hardware para o caminho GS observado. A medição da build copiada posteriormente exige um novo lançamento com identificação do binário. A captura não inclui vídeo sincronizado nem indicação confiável da cena, modo portátil/dock, perfil de energia ou suspensão.

## Resultados

Os valores da tabela são medianas das janelas emitidas. Elas têm durações distintas, especialmente durante travamentos.

| Sufixo do log | Janelas | FPS do host | Flips/s do guest | GS por janela (ms) | GLES por janela (ms) |
| --- | ---: | ---: | ---: | ---: | ---: |
| 1796162985 | 25 | 11,1 | 4,8 | 86,58 | 2,71 |
| 1796163596 | 19 | 11,1 | 4,8 | 86,54 | 2,74 |
| 1796164032 | 12 | 15,05 | 3,9 | 64,00 | 2,76 |
| 1796226482 | 252 | 9,9 | 0,0 | 97,90 | 2,76 |

- **A latência dominante está antes da apresentação GLES.** No arquivo principal, o overlay custou 0,03 ms por janela na mediana. A preparação após a captura do GS levou 0,46 ms na mediana das 141 linhas de `gs-frame`. Dessas linhas, 84 registraram entre 6 e 8 segundos dentro de `latchHostPresentationFrame()`. Esse conjunto tem viés para quadros lentos, pois o runtime emite todos os casos acima de 250 ms e amostra os demais.
- **Espera e conversão são custos distintos.** Nas 37 linhas amostradas de `gs-readback`, a espera pelo lock teve mediana de 13,19 ms e máximo de 314,45 ms. A conversão de pixels teve mediana de 34,15 ms e máximo de 60,39 ms em 640 × 512. Há janelas estáveis com cerca de 2 ms de lock e outras próximas de 125 ms. As amostras de lock e conversão não decompõem todos os bloqueios de vários segundos.
- **O worker do GS passou a maior parte do tempo em lotes classificados como `untracked`.** A mediana foi 90,5% em 107 registros. Essa é a categoria de trabalho do rasterizador, sem identificação da primitiva responsável nesses registros. O pico isolado de 719,52 s no latch aparece junto de uma janela com vblank e flips arredondados para zero. O log não permite distinguir suspensão, pausa externa ou bloqueio do runtime nesse caso.
- **Vblank e uploads podem avançar sem novos quadros do jogo.** O vblank do guest teve mediana de 49,4 Hz. Das 252 janelas, 134 registraram zero flips e a maior taxa registrada foi 8,7 flips/s. FPS do host, uploads e flips têm significados diferentes. A captura não demonstra 25 quadros novos por segundo.
- **O jogo ultrapassou a inicialização.** O ELF e a imagem ISO foram abertos a partir de `sdmc:/switch/aoe2/`, o EGL/GLES iniciou em 1280 × 720, houve leituras de dados concluídas, transferência de fonte e eventos de controle. O aviso de montagem do SD coexistiu com acesso bem-sucedido ao SD. Os avisos de IRX e de bind aparecem na inicialização de i.LINK. Essas ocorrências são relevantes para compatibilidade de rede, mas a captura não as vincula à latência de apresentação. Os eventos também não comprovam que uma partida chegou a funcionar.
- **Configuração observada.** `AOE2_LOG_FPS`, `AOE2_OVERLAY`, `AOE2_THREAD_DUMP` e `PS2X_GS_STATS` estavam ligados pelo `runtime.ini`. Sem overrides explícitos, as threads do GS e de apresentação registraram afinidade bem-sucedida nos cores 2 e 0. Parte das estatísticas foi quebrada em várias linhas pelo sink de log. As contagens acima usam somente campos que chegaram completos.

## Próxima medição

1. Registrar o SHA-256 do NRO efetivamente instalado e o `runtime.ini` de cada execução. Repetir o percurso com vídeo ou capturas datadas e entradas reproduzíveis, até uma partida com movimento. Registrar separadamente mudanças de cena, pausas e suspensões.
2. Correlacionar cada latch lento com espera pelo mutex, tempo de drenagem da fila, profundidade da fila, tempo de rasterização e conversão. Os logs atuais localizam o bloqueio no caminho GS. A separação dessas fases durante os bloqueios longos orienta a correção.
3. Usar os pontos de captura anteriores ao GS para validar a composição nativa com os mesmos pixels e ações. Medir eventos de quadro novo e conteúdo distinto durante movimento, além da latência de entrada. O critério de desempenho é sustentar 25 quadros novos por segundo no trecho jogável, com orçamento de 40 ms por quadro.

## Nova captura e módulo de memory card

Dois logs adicionais, `aoe2-1796243171-0.log` e `aoe2-1796243428-0.log`, foram copiados via MTP e comparados byte a byte com os originais. Estão preservados em `build/switch-menu-perf/console-logs-20261202-latest/`.

O segundo log confirma que a mudança de configuração chegou ao console: `native libmc: installed 17/17 functions`. O primeiro ainda registra `native libmc: off`. Isso mostra duas inicializações diferentes e também indica que o `native_modules.ini` foi ativado entre elas. Os logs não provam que os saves da imagem do cartão foram importados nem que o jogo carregou um perfil existente.

| Sufixo do log | Janelas FPS | Mediana FPS host | Mediana flips/s | Mediana GS (ms) | Mediana GLES (ms) |
| --- | ---: | ---: | ---: | ---: | ---: |
| 1796243171, cartão nativo desligado | 62 | 13,7 | 1,45 | 70,03 | 2,64 |
| 1796243428, cartão nativo ligado | 26 | 11,5 | 5,3 | 83,63 | 2,75 |

As sessões não são um teste A/B controlado. O intervalo de 13,7 contra 11,5 FPS não mede o efeito do cartão, já que as cenas e a duração diferem. O sinal novo de apresentação estável é que ambas têm `distinct_guest`, ao contrário do log anterior que não registrava essa métrica. Ainda assim, as medianas de flips permanecem muito abaixo de 25/s.

Os atrasos de latch persistem com o módulo de cartão ligado. A segunda sessão registra mediana de 130,77 ms nas 14 linhas de `[gs-frame]`, máximo de 17.943,57 ms e chamadas amostradas de `[gs-readback]` em torno de 27 ms de conversão, com esperas de lock que chegam a aproximadamente 312 ms. Isso confirma que habilitar o cartão não remove o gargalo de rasterização/readback.

## Coalescência de capturas GS — 2 de dezembro de 2026

Foi implementado no fork PS2Recomp `839158ada9552a40c009c5e3b624fb3db194466b` o snapshot de VRAM fora do lock usado pelo produtor, a remoção de `Flush`/`Sync(Presentation)` síncronos no latch Switch e a coalescência de capturas de vblank obsoletas dentro de cada lote da fila. Os comandos de desenho e transferência mantêm sua ordem; apenas capturas antigas sem consumidor são descartadas, e cada comando descartado continua sendo contado como concluído para os waiters. O NRO Release validado foi `build/docker-switch-release/aoe2_game.nro`, SHA-256 `353a726316fb88c84145c861830706f463fa81ee8c1cf253a42006ba3be049bd`.

No Ryujinx, `PS2X_GS_STATS=1` confirmou lotes com 37, 74 e 185 capturas obsoletas descartadas. As janelas estáveis do host chegaram a 25,1–29,6 FPS, mas houve pausas em que a fila chegou à capacidade de 2048 comandos, drenou lotes em 17,3–61,7 s e o FPS caiu para 0,3–0,7. O comando mais lento mudou de `CaptureFrame` para `TextureFlush`, `BeginTransfer` e `Submit`; o custo dominante restante é rasterização/operações GS e transferência, não GLES.

A validação não chegou a uma partida. O driver parou em `profile-submit`, ainda classificado como `select_player_ready`, mesmo com `memory_card=on` e `native libmc: installed 17/17 functions`. Essa configuração seleciona o backend de diretórios `mc0/` e não lê a imagem `mc0.ps2`; por isso não serve para validar a imagem copiada ao SD. As configurações ativas agora usam `memory_card=off` para passar libmc ao IOP/SIO2. As taxas de 25+ são do loop de apresentação do emulador e não demonstram 25 imagens novas do jogo: `distinct_guest` ficou em zero na maioria dessas janelas e os flips permaneceram irregulares. O próximo trabalho deve repetir a navegação com a imagem bruta ativa e só então medir uma partida com movimento.


## Experimentos de agendamento GS — 2 de dezembro de 2026

Foi feita uma comparação no Ryujinx do mesmo NRO Release com `PS2X_GS_THREADS=3` e `=2`, ambos com `PS2X_GS_STATS=1` e `AOE2_LOG_FPS=1`. O terceiro worker foi preso ao core 1; o worker existente ficou no core 0 e `GSThread` no core 2. Os logs estão em `build/switch-menu-perf/gs-threads-ab/threads-3.log` e `build/switch-validation/run.log` (cópia do segundo ensaio em `threads-2.log` ainda precisa ser preservada).

| Participantes | Mediana FPS do host | Mediana flips/s do guest | Lotes de 2.048 comandos (ms) |
| ---: | ---: | ---: | --- |
| 3 | 24,8 | 0,45 | 9.504; 26.424; 44.250 |
| 2 | 23,8 | 0,2 | 9.801; 25.708; 38.987 |

A diferença de FPS host não demonstra quadros novos do jogo: `distinct_guest` teve mediana zero nos dois runs, e ambos pararam em `profile-submit`, antes de qualquer partida. Os tempos de drenagem não mostram ganho consistente com o terceiro worker; o terceiro lote foi mais lento no ensaio de três participantes. A alteração de afinidade e o default de três participantes foram descartados, mantendo o padrão de dois workers.

Também foi testada uma opção experimental de filtragem nearest. Ela não foi mantida: o host continuou oscilando em torno de 20–31 FPS e ocorreram drenagens de 10,7, 32,0 e 49,1 segundos. Não há evidência de melhora em quadros distintos do guest, e essa opção alteraria a qualidade da imagem.

**Conclusão desta rodada:** as mudanças de captura já removem trabalho obsoleto, mas a rasterização GS continua sem throughput suficiente e o gargalo ainda impede uma medição de gameplay. A próxima otimização precisa reduzir o custo por pixel da rasterização/textura no PS2Recomp ou encaminhar esses draws ao presenter GLES; primeiro será necessário destravar a navegação do cartão/perfil para medir o orçamento de 40 ms em uma cena com movimento.

## Deko3D ON13 e perfil do shadow CPU — 2 de dezembro de 2026

O NRO ON13 do worktree do Claude foi validado pelo Ryujinx com SHA-256 `a286a6808177f54912e9da41a1bf799da2969a127f46c8f223cd8a562a837beb`. A seleção do backend e o diagnóstico de render target precisam estar em `runtime.ini` (`PS2X_GS_BACKEND=deko3d` e `PS2X_GS_DEKO3D_SHOW_RT=1`); exportar essas variáveis no processo do Ryujinx não as passa ao NRO Horizon. Com o arquivo correto, o log confirma `decision requested=1`, inicialização do dispositivo Deko3D e `GPU primitive device active (B1)`.

A prova da sentinela falhou de forma conclusiva: o primeiro readback deu `px0=0,0,0,0`, embora o clear esperado fosse RGBA `0x12,0x34,0x56,0xFF`. Após 300 EndFrames, `rt_nonzero_max=0` e `rt_frames_with_pixels=0`. O Ryujinx mostra a tela preta, e não se pode atribuir o resultado ao mapeamento de cores nem a textura ausente: até o clear não é observado no buffer transferido. O artefato inicial está em `build/switch-validation/artifacts/on13-deko-selected-*.log`.

O mesmo NRO ainda mantém a rasterização CPU como shadow. Em uma janela com profiling ligado, `[gsstats]` mediu `untracked=82.8%` do tempo do worker, `idle=4.7%`, aproximadamente 1,74 milhão de pixels escritos por segundo e um maior triângulo texturizado com caixa de 327.680 pixels; logo depois, a fila de 2.048 comandos bloqueou o produtor por 6,2 s. Em outra janela, o worker gastou 59,2% do tempo em `alone`, associado a 0,76 Mpx/s. O resumo Deko após 300 EndFrames registrou 138 draws só de sprites, nenhum triângulo, 1.852 draws texturizados ignorados e nenhum byte não zero no RT. O host ficou majoritariamente em 12–15 FPS e o cenário continuou preto antes da navegação.

Esses resultados isolam dois gates antes de qualquer alegação de 25 FPS: corrigir o ciclo clear/render-target/cópia para que a sentinela seja lida, e implementar cobertura GS GPU suficiente para a cena (sobretudo texturas) e depois remover a rasterização shadow do caminho crítico. O perfil atual não é uma partida nem mede FPS de gameplay.

## A/B de interpolação CPU — 2 de dezembro de 2026

Foi compilado um NRO Release com uma opção experimental `PS2X_GS_FAST_BARYCENTRIC=1` que substituía a avaliação independente dos pesos barycentric pelo gradiente horizontal por linha. O build foi `build/switch-validation/artifacts/aoe2_game-cpu-fast-barycentric-ab.nro`, SHA-256 `95202f260cf715c8eb7fe3cfff20385d621b949d380d5518c2a89685f0619714`. Baseline e variante usaram esse mesmo NRO e a mesma duração/cenário de 50 s, alterando somente a opção no `runtime.ini`.

O resultado não mostrou ganho convincente: ambas tiveram FPS host de aproximadamente 20–26 nas janelas comuns, flips do guest irregulares e nenhuma sequência sustentada de quadros distintos. A fila bloqueou por 9,6 s no baseline e por 13,9 s com a variante; os perfis ocorreram em estados diferentes da cena, então não provam regressão causada pela matemática incremental, mas também não justificam mantê-la. A mudança foi removida. Logs completos: `fast-barycentric-baseline-*.log` e `fast-barycentric-fast-*.log` sob `build/switch-validation/artifacts/`. O host continua próximo de 25 FPS em alguns intervalos sem que o guest produza quadros novos na mesma taxa.

## Deko3D presenter com shadow CPU — 2 de dezembro de 2026

O ON13 foi executado com `PS2X_GS_BACKEND=deko3d`, mas sem `PS2X_GS_DEKO3D_SHOW_RT`. Assim, o Deko3D apresentou o frame autoritativo do shadow CPU, sem tentar mostrar o render target GS preto. O presenter concluiu 600 presents sem erro e registrou média de 1,52 ms. A captura chegou ao estado de carregamento/tela de perfil, confirmando que o caminho presenter→swapchain funciona com o frame CPU.

Isso elimina o tempo de apresentação Deko como gargalo principal: durante a mesma sessão, o host ficou em 13–17 FPS, guest flips tipicamente entre 0–2/s e a conversão/readback GS em torno de 65–73 ms; a fila voltou a bloquear por 7,7 e 8,3 s. Portanto, otimizar a swapchain não resolve o throughput. A próxima fase precisa fazer clear/readback do RT funcionarem e então levar a rasterização/texturas ao GPU, removendo o shadow CPU do hot path. Logs: `build/switch-validation/artifacts/on13-deko-cpu-shadow-*.log`; captura: `on13-deko-cpu-shadow-screen.png`.

## A/B de endereçamento do readback CPU — 2 de dezembro de 2026

Uma otimização experimental em `CopyDisplayPixels` resolveu o endereço GS por trecho de coluna em vez de repetir a resolução completa em cada pixel. A equivalência visual foi conferida contra `PixelStorageTraits::Read` em 384 regiões por formato (CT32, CT24, CT16 e CT16S), incluindo wrap, alinhamentos e alpha; todas as comparações passaram. Porém, um microbenchmark host de 35 cópias 640×448 por formato não mostrou aceleração: CT32 9,28→9,68 ms, CT24 9,04→8,15 ms, CT16 25,59→25,95 ms e CT16S 25,78→25,96 ms. A alteração foi removida por não demonstrar ganho consistente.

O NRO experimental `build/docker-switch-release/aoe2_game.nro` (SHA-256 `460f168c8dfc72b86907e34b51880b0a487341a1538a74bba0af93841cdc169f`) compilou e iniciou no Ryujinx. Nas janelas de tela de perfil, o host oscilou entre 19,6 e 29,1 FPS e `gs_readback` entre ~24 e 39 ms, mas isso não é gameplay nem comparação A/B controlada. A automação ficou em Select Player, com “New Player” destacado, e não entrou no mapa. Mais importante, o worker ainda bloqueou a fila por 48,9 s e 43,7 s; o latch ficou parado nesses intervalos. Captura: `.playwright-mcp/switch/switch-native-profile-new-player.png`; log: `build/switch-validation/run.log` e `scenario.log`.

Esta rodada rejeita a micro-otimização de endereço como solução de FPS. O próximo trabalho deve mirar o comando que impede a thread GS de drenar a fila por dezenas de segundos, e destravar a transição do perfil/cartão para permitir medir quadros distintos em gameplay.

## Perfil do worker GS com estatísticas detalhadas — 2 de dezembro de 2026

Uma sessão limpa do NRO Release baseline (`2c79ffb61e75ed3028835de728d9c89fa002f6c447d44a3a7deec66c9b886e3b`) foi executada com `AOE2_LOG_FPS=1` e `PS2X_GS_STATS=1`, no modo GS. Em dois drains problemáticos, a thread processou 787 comandos em 12,05 s e 2.048 em 10,54 s. O comando individual mais lento foi `TextureFlush` (kind 4, 623 ms) no primeiro lote e `Submit` (kind 0, 947 ms) no segundo. O período completo chegou a drenar 2.048 comandos em 47,94 s; o produtor bloqueou por 44,83 s e o latch pelo mesmo intervalo. Foram coalescidos 157 `CaptureFrame` obsoletos, então as capturas não explicam sozinhas a pausa.

No lote de 2.048, 93,5% do tempo contabilizado foi `untracked`, com 2,03 milhões de pixels escritos/s e 0,98 milhão de pixels internos/s. O maior draw continuou sendo um triângulo texturizado com caixa de 327.680 pixels (`kind=4` no contador de primitiva), `tex=0x2`, `frame=0x2`; nesse perfil, `LoadClut` foi o comando individual mais lento (882,73 ms). Em outro intervalo, 66% do worker foi `alone`, a 0,68 milhão de pixels escritos/s. O host atingiu picos de 28–29 FPS, mas em outros intervalos caiu para 0–2 FPS, com guest flips geralmente abaixo de 12/s. A automação terminou ainda na seleção de jogador, portanto nenhuma métrica é de partida.

O resultado aponta a rasterização de draws texturizados e a serialização em `untracked`/`TextureFlush` como gargalos dominantes. A otimização experimental de conversão de readback não melhorou o microbenchmark e foi removida. Prioridade coordenada para o backend Deko3D: primeiro fazer o clear/readback da sentinela funcionar; depois cobrir os draws texturizados e triângulos que hoje deixam o volume principal de rasterização e amostragem no shadow CPU. A validação completa continua pendente da automação da criação de perfil e do hardware Switch não conectado.

## Tentativa controller-only e confirmação do hotspot — 3 de dezembro de 2026

Uma execução adicional do mesmo NRO Release baseline (`2c79ffb61e75ed3028835de728d9c89fa002f6c447d44a3a7deec66c9b886e3b`) desativou mouse e teclado USB no Ryujinx e dirigiu a tela por `WindowKeyboard` mapeado ao controle. O cenário chegou visualmente ao modal **New Player**, mas o botão B não abriu o OSK; a automação interrompeu antes de enviar texto. Portanto, não há captura ou FPS de gameplay nesta tentativa. Os artefatos completos estão em `build/switch-validation/artifacts/controller-only-random-map-{run,scenario}-20261202-2305.log` e `controller-only-profile-name-no-osk-20261202-2305.png`.

O perfil repetiu a associação entre o bloqueio e o rasterizador: drenos de 2.048/2.049 comandos levaram 48,71 s e 47,31 s, com a fila cheia por 45,57 s e 43,96 s. Nessas janelas, `untracked` consumiu 93,9% e 93,1% do tempo do worker; o maior draw continuou sendo um triângulo texturizado de caixa 327.680 px (`tex=0x2`, `frame=0x2`, interpolação de textura linear). O FPS do host voltou a picos de 26–28 no menu, mas as janelas imediatamente após os drenos registraram 0,1–0,2 FPS e 0,0–0,1 guest flips/s. Janelas com 24–28 FPS do host também tiveram `distinct_guest=0`; não são prova de quadros novos nessa taxa.

Esse resultado confirma que o caminho GPU só terá impacto substancial quando retirar esse draw texturizado do shadow CPU. O worktree Deko3D em andamento registra que draws com `TME` ainda são ignorados no GPU. A ordem continua: provar clear/readback de um pixel sentinela no RT, depois implementar e validar o formato/textura/combinação que cobre o draw observado, preservando fallback para estados não suportados. O controle OSK continua sendo um bloqueio separado para medir gameplay; não deve ser confundido com a causa já medida de baixa taxa de quadros.

Na repetição com instrumentação, o driver passou a manter cada tecla até `[host-pad]` registrar o bit pressionado e liberado. Isso separou falhas de transporte de falhas de navegação: Start e Cross foram observados, o OSK abriu, e Cross inseriu `a` (o campo mostrou `aa`). Três Down e dois Right também foram observados, mas a captura final destacou **SPECIAL**, não **ENTER**. A automação parou antes de confirmar o nome. Isso demonstra que a sequência anterior dependia de uma pausa neutra maior entre bordas; o driver agora espera quatro segundos de neutralidade guest observada após cada liberação antes de repetir a sequência. Captura: `.playwright-mcp/switch/switch-gs-profile-name.png`; log e cenário correntes foram arquivados após a validação.

Uma repetição com D-pad em pulsos de 0,5 s e quatro segundos neutros produziu capturas por tecla. A sequência fixa não chegou ao ENTER: o foco observado foi `0` após Down×3, `SPACE` após Right×1 e `k` após Right×2. O resultado anterior de foco em `6/7` ocorreu com hold de 2 s, que repetia a navegação; reduzir o hold eliminou esse overshoot, mas revelou que o OSK fecha quando o Cross inicial digita `a`. O driver agora reabre o OSK após inserir essa letra, exige que permaneça visível depois de cada seta e só envia Cross final quando a captura detectar o highlight em ENTER. Artefatos da tentativa curta: `build/switch-validation/artifacts/controller-only-dpad-short-*20261203-0253-utc.*`.

Com o OSK explicitamente reaberto, ele permaneceu visível ao longo das cinco setas, mas o foco lido por cor seguiu `a → a → 0 → u → k`, diferente da sequência manual esperada; o driver recusou o Cross final e terminou sem confirmar o perfil. Isso localiza o próximo problema de automação em navegação/foco, com press/release HID já verificado. A mesma execução reforçou o resultado de performance: quatro drenos de 2.048 comandos levaram 15,22–17,02 s, com a fila cheia por 14,36–16,18 s. O worker ficou 95,1–95,3% em `untracked`; o triângulo texturizado `tex=0x2`, `frame=0x2`, box 327.680 px continuou dominante. Janelas de host caíram a 1,3–1,5 FPS e guest flips a 0,3–0,5/s durante esses drenos. Não houve gameplay e não se atingiu 25 FPS. Logs e capturas estão em `build/switch-validation/artifacts/controller-only-osk-reopen-*20261203-0300-utc.*`.

## Tentativa de entrada direta por teclado e repetição do perfil GS — 3 de dezembro de 2026

Uma validação Release no Ryujinx habilitou somente o teclado USB emulado (`--controller-only --pad-keyboard`), com o mesmo NRO baseline (`2c79ffb61e75ed3028835de728d9c89fa002f6c447d44a3a7deec66c9b886e3b`). O controle abriu o diálogo New Player e focou o campo de nome. A checagem visual detectou que `AOK` não chegou ao campo vazio e encerrou a automação antes de confirmar o nome ou chegar ao mapa. Não há FPS de gameplay.

As 59 janelas registradas tiveram mediana de 22,1 FPS do host (máximo 39,6), mas guest flips tiveram mediana 0,0/s, máximo 8,0/s e nenhuma janela alcançou 25/s. Seis esperas por fila cheia duraram 13,23, 14,90, 42,97, 18,03, 35,20 e 52,32 s. Os picos do host seguem sem representar quadros novos do jogo. O caminho de apresentação CPU continua muito abaixo do objetivo; a remoção do triângulo texturizado da rasterização CPU é indispensável. Evidência arquivada em `build/switch-validation/artifacts/controller-only-pad-keyboard-20261203-0017/`.

Uma repetição com limite de 600 s chegou ao mesmo campo e confirmou a falha: o texto USB continuou invisível no campo. O host marcou mediana de 23,5 FPS e máximo de 47,4; guest flips ficaram em 0,1/s de mediana, máximo 8,8/s e zero janelas em 25/s. Houve seis filas cheias de 7,12–51,13 s. A captura ainda mostra o campo vazio, então a automação não entrou no jogo. Essa sessão não comprova desempenho de gameplay nem valida entrada por teclado. Evidência completa: `build/switch-validation/artifacts/controller-only-pad-keyboard-600s-20261203-0024/`.

## A/B de quatro participantes de rasterização — 3 de dezembro de 2026

Com o mesmo NRO Release, forcei `PS2X_GS_THREADS=4` no Ryujinx para testar paralelismo sem alterar o rasterizador. O runtime confirmou quatro participantes, mas os três workers foram todos fixados no core 0; a fila ficou cheia por 13,92, 14,85, 42,50, 32,79 e 37,16 s. Em 43 janelas, o host teve mediana de 25,1 FPS e pico de 39,5, enquanto guest flips tiveram mediana de 1,0/s, máximo de 10,8/s e zero janelas em 25/s. Não houve gameplay.

Uma build experimental distribuiu os workers adicionais entre os cores 0 e 2 (`GSRaster1→0`, `GSRaster2→2`, `GSRaster3→0`). Houve dois bloqueios menores no começo (11,56 e 5,94 s), mas outros quatro duraram 32,04–50,44 s. Em 57 janelas, o host marcou mediana de 23,1 FPS; guest flips, 0,1/s de mediana e 9,0/s de máximo, com zero janelas em 25/s. A mediana dos bloqueios foi 34,20 s contra 32,79 s no teste anterior; não há ganho consistente, então a mudança de afinidade foi revertida. As duas sessões ficaram antes do gameplay e não comprovam o alvo de FPS. Evidências: `build/switch-validation/artifacts/controller-only-gs-threads4-20261203/` e `build/switch-validation/artifacts/controller-only-gs-threads4-distributed-20261203/`.

## Experimento de viewport nativo combinado — 3 de dezembro de 2026

Compilei Release com `--experimental-expanded-viewport --experimental-native-graphics` (NRO SHA-256 `74d30f3e199c929dd0420de72fbd2efa14f85c84a9605ff24e276e7089f9e267`) e validei `--mode native --scenario random-map-start --run-seconds 360 --controller-only`, com overlay, FPS e estatísticas GS habilitados. A captura confirma a tela Select Player e a OSK, mas a automação não passou do perfil e não houve `[map-prepare]` nem `[map-submit]`. O modo registra explicitamente `map-only: menus and HUD are not implemented`; portanto, esta compilação não é uma apresentação nativa completa nem prova o bypass do GS. O caminho de menu ainda fez readback GS de aproximadamente 126–275 ms por lote; host ficou em 6,4–7,6 FPS em intervalos estáveis e guest flips em 2,9–6,4/s. As drenagens observadas duraram 15,77–60,70 s, com 90,6–95,3% do tempo GS em trabalho `untracked`. Nenhuma janela chegou a 25 FPS e não houve gameplay. Isso confirma que ativar as duas flags atuais, por si só, não remove o gargalo. Artefato e evidência completa: `build/switch-validation/artifacts/native-viewport-experiment-20261203/`.

## Ryujinx teclado HID e fluxo de criação de perfil — 3 de dezembro de 2026

Uma repetição Release do NRO baseline `2c79ffb61e75ed3028835de728d9c89fa002f6c447d44a3a7deec66c9b886e3b` combinou controle verificado, mouse e teclado habilitados. O driver enviou `a`, `o` e `k` mantendo cada tecla até o guest registrar os edges HID; os logs confirmam usages `0x4`, `0x12` e `0xe`, com press/release. Mesmo assim, a captura continua mostrando o campo vazio. Isso separa o transporte HID (funcional) do consumo desses caracteres pelo diálogo (ainda não resolvido).

O parser do cenário também tinha um defeito independente: esperava usage com dois dígitos hexadecimais (`0x04`), enquanto o runtime registra sem zero à esquerda (`0x4`). O driver agora aceita ambos e espera por confirmação do guest antes de avançar. A tentativa ainda parou em `profile-name`; não chegou ao mapa.

Em 65 janelas antes do jogo, FPS do host teve mediana 22,8 e pico 37,9, mas flips do guest tiveram mediana 0,1/s e pico 8,8/s. Houve longos intervalos com host ~19,6 FPS e zero flips, além de quedas a ~0,2 FPS durante as drenagens da fila. Esses números não demonstram 25 FPS nem gameplay. O log confirma novamente `gs_readback` em ~32–45 ms e as capturas mostram a tela de perfil. Evidências atuais: `build/switch-validation/run.log`, `scenario.log`, `scenario-gs.json` e `.playwright-mcp/switch/switch-gs-profile-name.png`.

Próxima investigação de input: testar o teclado HID enquanto a OSK do jogo estiver aberta ou validar o fluxo por controle até o ENTER, sem inferir sucesso apenas do registro de eventos HID. A prioridade de FPS permanece transferir o triângulo texturizado dominante ao backend GPU e remover o shadow CPU do caminho crítico, após a prova de clear/readback Deko3D.

## Hipótese de coerência L2 para readback Deko3D — 3 de dezembro de 2026

O `EndFrame` atual grava `dkCmdBufCopyImageToBuffer`, submete a lista e aguarda `dkQueueWaitIdle`; não grava uma barreira explícita de invalidação L2 entre a cópia e a leitura CPU. O código-fonte Deko3D pinned no repositório confirma que a cópia usa o copy engine e que `DkInvalidateFlags_L2Cache` em `dkCmdBufBarrier` emite flush/invalidate L2. O Primer oficial esclarece que a ordenação entre engines depende de barreiras e que o waitIdle apenas sinaliza/espera uma fence.

Uma nota técnica de RSDuck sobre Deko3D descreve um caso específico em que readback seguido diretamente de fence pode retornar dados inválidos; recomenda inserir um NOP 3D (`0x80000040`) e `dkCmdBufBarrier(DkBarrier_None, DkInvalidateFlags_L2Cache)` após a cópia e antes da espera/read CPU. A combinação se encaixa no sintoma atual (clear sentinela e todos os bytes lidos como zero), mas ainda é uma hipótese: o waitIdle pinned também agenda operações 3D/fence e é preciso provar se a barreira explícita muda o resultado.

Solicitei ao Claude um build diagnóstico que compare os bytes do clear antes/depois dessa sequência, sem alterar o worktree dele. Se o sentinel ficar visível, esse mesmo protocolo deve ser validado com readback repetido e depois removido do caminho de apresentação contínuo, para não pagar uma sincronização GPU→CPU por frame. Referências: [Deko3D Primer — ordering, barriers e waitIdle](https://github.com/devkitPro/deko3d/blob/master/Primer.md#L477-L515), [fonte pinned da cópia image-to-buffer](https://github.com/devkitPro/deko3d/blob/master/source/dk_image.cpp#L815-L930), [notas técnicas sobre readback e L2](https://gist.github.com/RSDuck/b60d89fbcb4374977cb8fbc7fccdbde4#L72-L84).


## Ryujinx Release e navegação até o mapa — 3 de dezembro de 2026

O NRO Release `build/docker-switch-release/aoe2_game.nro` (SHA-256 `dd23704740b03c1785a27ef72f2be9f0e46285ca407003f90f7f3904b84fd3aa`) voltou a iniciar no Ryujinx. Três repetições da automação controller-only/híbrida confirmaram o transporte de controle e a abertura do diálogo de perfil, mas nenhuma alcançou o mapa. A captura mostrou a OSK aberta com o nome `aa`; a sequência de D-pad alcançou ENTER, mas a tentativa de seguir para EXIT percorreu `backspace → space → u → k`. Os cliques xdotool não fecharam a OSK. A causa ainda não está resolvida, portanto esta rodada não mede gameplay.

A execução instrumentada (`AOE2_LOG_FPS=1`, `PS2X_GS_STATS=1`) gerou 54 janelas antes de parar em `profile-name`. Host FPS teve mediana 22,0 e máximo 48,3; guest flips tiveram mediana 0,25/s e máximo 7,9/s; `distinct_guest` teve mediana zero. Esses picos do host não são FPS de jogo. Nas 21 amostras do worker, `untracked` teve mediana de 95,0%. Os drenos de 2.048 comandos tiveram mediana de 16,20 s e máximo de 54,76 s; a fila ficou cheia por mediana de 15,97 s e máximo de 51,88 s. O maior draw continuou sendo um triângulo texturizado PSMCT16 bilinear de caixa 327.680 px. O readback GS teve mediana de 32,62 ms nas janelas, com máximos de 10,34 s e 51,91 s durante as pausas. Não houve `[map-prepare]` nem `[map-submit]`.

As evidências completas foram preservadas em `build/switch-validation/artifacts/profile-exit-dpad-result-20261203/`. Elas reiteram que o caminho CPU continua muito longe do orçamento de 40 ms em drenagens de fila e que a prioridade gráfica segue sendo resolver clear/readback Deko3D e implementar o draw texturizado observado sem shadow CPU. O próximo teste de desempenho deve ocorrer em gameplay móvel e comparar quadros guest distintos; esta execução não satisfaz esse gate.


### Repetição do gate de perfil e throughput — 3 de dezembro de 2026

Na tentativa seguinte, a automação confirmou novamente o foco em ENTER. Up percorreu `backspace → space → u → k → a → 0`; Right partindo de `0` seguiu `space → u → v → w → x → y → z → - → .`. O limite de execução chegou antes de EXIT e o mapa não foi submetido. Evidências: `build/switch-validation/artifacts/profile-exit-right-row-result-20261203/`.

Nas 64 janelas instrumentadas, host FPS teve mediana 19,2 e máximo 37,7; guest flips tiveram mediana 0,4/s e máximo 10,0/s; `distinct_guest` teve mediana zero. As 32 medições de worker registraram mediana de 95,0% em `untracked`. Drenos de 2.048 comandos: mediana 16,36 s, máximo 53,31 s. Fila cheia: mediana 15,58 s, máximo 50,71 s. Não houve gameplay, então esse resultado não pode ser contado como FPS de partida nem como validação do objetivo de 25 FPS.

## A/B de interpolação incremental do rasterizador — 3 de dezembro de 2026

Testei uma mudança no `gs_cpu_backend.cpp` que substituía parte dos cálculos baricêntricos por incrementos por pixel, com reseed a cada quatro colunas. Baseline e candidata usaram o mesmo comando de validação Release no Ryujinx (`--mode gs --scenario smoke`, 180 s, overlay FPS e estatísticas GS). As duas execuções pararam no diálogo de perfil; `map_submitted=false`, portanto nenhuma mede gameplay.

O throughput registrado variou bastante entre lotes. Nos últimos drenos completos comparáveis, o baseline marcou 2,08 Mpx/s e 43,47 s para 2.048 comandos; a candidata marcou 2,01 Mpx/s e 44,66 s. Em lotes anteriores, os resultados variaram de 1,69 a 2,09 Mpx/s no baseline e de 1,36 a 2,13 Mpx/s na candidata. A amostra é pequena e a cena não avançou exatamente no mesmo estado; isso não prova regressão, mas tampouco demonstra ganho consistente. Reverti a alteração e mantive o baseline.

Os arquivos `run.log`, `scenario.log` e `scenario-gs.json` estão em `build/switch-validation/artifacts/cpu-row-delta-ab-20261203/{baseline,candidate}/`; o NRO candidato está preservado junto da pasta `candidate/`. O próximo avanço de performance precisa vir do backend GPU: comprovar clear/readback sentinela e então rasterizar o draw texturizado PSMCT16 de 327.680 px que domina o caminho CPU. Atingir 25 FPS de gameplay móvel continua sem evidência.

## Busca estendida de EXIT na OSK — 3 de dezembro de 2026

Ampliei a navegação visualmente verificada da OSK e usei o NRO Release baseline `dd237047…84fd3aa` por 600 s no Ryujinx. A automação passou por `ENTER → 0` e percorreu a linha seguinte até a tecla `,`, mas o limite encerrou o cenário antes de detectar `EXIT`; `map_submitted=false`. Isso confirma que o limite anterior de 180 s era curto, mas também mostra que a navegação ainda consome tempo demais sob o bloqueio GS. O ajuste agora permite até 40 movimentos de foco a partir de `0`; a próxima repetição precisa de janela maior.

Nas 169 janelas registradas, host FPS teve mediana 19,6 e máximo 39,9, mas guest flips tiveram mediana 0,0/s e máximo 10,8/s; `distinct_guest` ficou em zero na mediana e nunca passou de 1 por janela. A taxa escrita GS mediana foi 2,03 Mpx/s; `untracked` mediano foi 94,9% nas 32 amostras do worker. Vinte e oito drenos de 2.048 comandos tiveram mediana de 16,37 s e máximo de 53,61 s; a fila cheia teve mediana de 15,44 s e máximo de 50,42 s. O maior triângulo continuou texturizado, PSMCT16, caixa de 327.680 px. A sessão não chegou ao mapa, não mede gameplay e não atinge 25 FPS.

Logs, captura do cenário e telas por movimento estão preservados em `build/switch-validation/artifacts/profile-exit-right-row-extended-20261203/`.

Uma repetição de 20 minutos revelou por que a busca anterior nunca encontraria `EXIT`: `Right` percorre `space → u…z → pontuação → DEL → arrow-down → u…` e repete esse ciclo. Interrompi a tentativa depois de confirmar a repetição visual até `z`; `map_submitted=false`. A medição tinha 157 janelas: host FPS mediano 19,6 (máximo 39,4), guest flips mediano 0,0/s (máximo 9,9), `distinct_guest` mediano 0, taxa GS mediana 2,02 Mpx/s, `untracked` mediano 95,0%, e 52 drenos de 2.048 comandos com mediana de 16,43 s e máximo de 54,21 s. Evidências: `build/switch-validation/artifacts/profile-exit-right-cycle-aborted-20261203/`.

Atualizei o driver para parar em `DEL` e seguir `Up` com verificação da tecla destacada, caminho que deve passar por `CAPS → ACCENT → EXIT`. Essa transição ainda requer validação. O jogo continua sem gameplay medido; o resultado reforça que não há 25 FPS enquanto o GS CPU permanece no caminho crítico.

## Exploração vertical da OSK — 3 de dezembro de 2026

O caminho `DEL → Up` também não alcança `EXIT`: as capturas mostram `arrow-down → u → k → a → 0 → space → u → k`, repetindo o ciclo. A próxima hipótese testada foi `Down` a partir de `0`; o foco foi para `space`, não `a`, então o driver interrompeu sem confirmar nem submeter o perfil. Evidências: `build/switch-validation/artifacts/profile-exit-down-from-zero-20261203/`.

Nessa execução de aproximadamente 13 minutos, host FPS teve mediana 19,6 e máximo 38,5; guest flips, mediana 0,0/s e máximo 9,8/s; `distinct_guest` teve mediana 0; throughput GS escrito mediano 2,02 Mpx/s; worker `untracked` mediano 95,1%. Trinta e sete drenos de 2.048 comandos duraram mediana 16,51 s e máximo 56,09 s. O cenário permaneceu no perfil, sem gameplay. O objetivo de 25 FPS reais continua sem medição positiva.

## Tentativa de fechar a OSK com START — 3 de dezembro de 2026

No Release baseline `dd237047…84fd3aa`, testei um toque de START assim que o campo de nome abriu a OSK, antes de executar a navegação D-pad. O registro `[host-pad]` confirmou press e release, mas a captura seguinte ainda mostrava a OSK; portanto START não a fecha nesse estado. A automação continuou, chegou a `ENTER` e depois a `Backspace`, mas não confirmou o perfil nem submeteu o mapa. Interrompi a sessão após confirmar o bloqueio prolongado e arquivei logs e capturas em `build/switch-validation/artifacts/start-probe-profile-route-20261203-0811/`.

Nas 51 janelas anteriores à interrupção, FPS do host teve mediana 23,0 e máximo 39,9. Guest flips tiveram mediana 0,4/s e máximo 10,7/s; `distinct_guest` teve mediana zero e máximo 1 por janela. Dezesseis bloqueios de fila cheia variaram de 7,24 a 50,91 s, mediana 15,57 s. Mesmo antes do gameplay, os picos do host não correspondiam a 25 quadros guest distintos por segundo. Não houve `[map-submit]`; essa execução não mede FPS de partida. Os drenos de 2.048 comandos confirmam que o GS CPU continua sendo o gargalo medido, enquanto a OSK é um bloqueio separado da automação.

## Ativação da tecla ENTER da OSK — 3 de dezembro de 2026

Testei a rota visual `Down×3 → Right×4` a partir do foco inicial `a`, que chegou à tecla **ENTER**. Pressionar Cross com ENTER destacado não fechou o teclado; a validação encerrou com `map_submitted=false`. As telas por movimento e logs estão em `build/switch-validation/artifacts/profile-osk-enter-cross-still-open-20261203-1200/`. Com isso, as tentativas observadas de Start, mouse em EXIT e Cross em ENTER não fecham a OSK. O fluxo ainda não alcança o mapa.

Essa sessão registrou 107 janelas: FPS host mediano 19,7 e máximo 39,0; guest flips medianos 0,0/s e máximo 9,8/s; `distinct_guest` mediano 0 e máximo 2 por janela. Quinze bloqueios da fila de 2.048 comandos duraram mediana 15,84 s e máximo 51,62 s. Não houve gameplay. O baseline permanece muito abaixo de 25 quadros guest distintos por segundo; a prova de desempenho continua dependendo de substituir o draw texturizado dominante no GS CPU pelo backend GPU.

## Reteste da rota da OSK e latência do GS — 3 de dezembro de 2026

Repeti o cenário `random-map-start` no NRO Release baseline `dd237047…84fd3aa`, com logging de FPS/GS. A navegação foi observada até `ENTER`; ao seguir por Up, o foco passou por `backspace → space → u → k → a → 0`. Right a partir de `0` passou por `space → u → v → w → x → y → z`. Interrompi a sessão antes de EXIT e do mapa. Portanto, a nova espera de até 60 s depois da confirmação em EXIT ainda não foi exercitada, e este run não mede gameplay.

Em 80 janelas, FPS do host teve mediana 19,6 e máximo 45,3; flips guest tiveram mediana 0,25/s e máximo 8,8/s. Vinte e oito bloqueios de fila cheia duraram mediana 15,83 s e máximo 51,35 s. A automação confirma que a fila GS bloqueia a exploração da interface por dezenas de segundos; ela não demonstra que a espera visual após uma entrada resolva o submit. Logs e telas estão em `build/switch-validation/artifacts/profile-enter-drain-wait-20261203-1224/`.

## Readback ON14 com barreira L2 — 3 de dezembro de 2026

Validei no Ryujinx o NRO Debug de Claude (`.worktrees/gs-deko3d/build/docker-switch/aoe2_game.nro`, SHA-256 `4f0493117e5ee265b2228810beb2a03d6248531657f03ea5f0366e8c7490a3c4`) com `PS2X_GS_BACKEND=deko3d` e `PS2X_GS_DEKO3D_SHOW_RT=1`. O log confirmou `decision requested=1` e a configuração do readback. A captura permanece preta.

A leitura inicial às 00:00:04.216 retornou oito bytes zero, mas precedeu o primeiro draw às 00:00:09.705 e não pode ser usada como resultado do clear sentinel. Depois de 300 EndFrames, com 108 draws e 35 submits, os contadores mostraram `rt_nonzero_bytes=0`, `rt_nonzero_max=0` e `rt_frames_with_pixels=0`. Assim, o barrier L2 depois de `CopyImageToBuffer` ainda não provou a leitura do sentinel `0x12,0x34,0x56,0xFF`; a próxima versão precisa registrar bytes após um clear submitido e lido no mesmo fluxo.

O cenário ficou esperando o boot e não chegou à interface. As 56 janelas de logging tiveram FPS host mediano 14,25 e guest flips medianos 0/s; o readback síncrono diagnóstico teve mediana de 63,5 ms, então esses valores não são benchmark do caminho de produção. Evidências e capturas em `build/switch-validation/artifacts/deko3d-on14-l2-readback-20261203/`. O gate de clear/readback permanece aberto e o draw texturizado ainda é pulado no GPU.

## Fast-path de amostragem nearest para triagem — 3 de dezembro de 2026

Compilei o Release com o experimento opt-in `PS2X_GS_FORCE_NEAREST_LARGE_PSMCT16=1`, que troca bilinear por nearest apenas em triângulos texturizados FST PSMCT16 com bounding box de pelo menos 65.536 pixels. O padrão continua desligado. O NRO usado foi `build/docker-switch-release/aoe2_game.nro`, SHA-256 `d64bc656dd63cfa27e45695d87767ce02f0e4608c0d8c2c7dc4bf48f16bd39c9`.

No Ryujinx, o log confirma `[gs-perf] forcing nearest for large PSMCT16 triangle`. As janelas posteriores ficaram em torno de 2,37–2,46 Mpx/s escritos, contra janelas anteriores do mesmo NRO com override `=0` em torno de 1,43–1,86 Mpx/s. Isso é somente um indício: os runs não foram A/B controlados e usaram cenas diferentes. Não se deve inferir a mesma aceleração no Switch físico nem aceitar a alteração visual sem comparar a imagem.

A fila GS ainda encheu repetidamente. Os bloqueios `[gs-queue-full]` neste candidato ficaram em torno de 10–17 s nas últimas amostras; houve drenos de 2.048 comandos acima de 11 s. Guest flips continuaram em janelas isoladas na faixa de 7–10/s, abaixo de 25 quadros/s. O cenário `random-map-start` atravessou a criação do perfil e chegou à OSK do nome, mas terminou antes de submeter o perfil e carregar o mapa. Portanto, esta medição não é gameplay e não satisfaz o gate de 25 FPS.

Logs e telas deste candidato: `build/switch-validation/artifacts/nearest-large-psmct16-ab-20261203/candidate/`. O baseline de override `=0` está em `.../baseline/`; ele terminou antes da mesma etapa de OSK, então a comparação permanece exploratória. O experimento não elimina o custo de rasterização CPU nem justifica ativar nearest por padrão.

## ON15: sentinel de readback expira na fila — 3 de dezembro de 2026

Validei no Ryujinx o NRO Debug de Claude, SHA-256 `ce2267e8de073c8c1a0e1564de3332484ae27a3b505ec7140f80e9d82b87a8f9`, com `PS2X_GS_BACKEND=deko3d` e `PS2X_GS_DEKO3D_SHOW_RT=1`. A prova one-shot reportou `wait=2`, pixels `0,0,0,0` e sentinel esperado `18,52,86,255`. No header devkitPro esse retorno é `DkResult_Timeout`; logo a fila não concluiu o clear/copy/fence em cinco segundos. O resultado não é explicado apenas por visibilidade de cache.

A mesma execução marcou readback zero e permaneceu no boot, sem gameplay. Houve bloqueios `[gs-queue-full]` de 7,0 s, 9,1 s, 48,0 s e 54,8 s; janelas estáveis do host ficaram por volta de 11–14 FPS e guest flips abaixo de 6/s. Com `SHOW_RT=1`, o readback GS apresentou picos de 48–55 s e cerca de 74–104 ms nas janelas seguintes. Esses números são diagnósticos, não um benchmark do caminho de produção. O backend ainda mantém a sombra CPU e não demonstra apresentação completa.

Artefatos em `build/switch-validation/artifacts/deko3d-on15-fence-timeout-20261203/`. O próximo gate é explicar por que a fila/fence Deko não termina e comprovar pixels não-zero após o clear. O alvo de 25 FPS reais continua sem evidência positiva.

## Release limpo: profile ainda bloqueia gameplay — 3 de dezembro de 2026

Validei `build/docker-switch-release/aoe2_game.nro` (SHA-256 `ff59b2887cbf0132cda7798e16f365f5f2f86ffe9810c6d0e45816b0fc735d17`) em Ryujinx, modo `native`, cenário `random-map-start`, com `AOE2_LOG_FPS=1`, mouse e teclado emulados. O log confirma que o módulo nativo recebe `mc0=sdmc:/switch/aoe2/mc0` e `mc1=sdmc:/switch/aoe2/mc1`, mas a tela continua mostrando `---KB`; a automação chegou ao campo de nome e parou porque a OSK não abriu. Portanto, ainda não houve gameplay nem medição de FPS em mapa.

Nas janelas estáveis do menu, o host ficou em 28–30 FPS, enquanto `guest_flips` ficou em 6,9–9,9/s. `gs_readback` consumiu 31–33 ms por janela e GLES 2,4–2,7 ms. Em janelas de stall, `guest_flips` caiu para ~0,1/s e `gs_readback` registrou médias de 3,5–5,1 s, com máximos de ~35–50 s. Isso localiza o gargalo medido antes da apresentação GLES, no caminho de produção/readback do GS; não prova que rasterização, lock ou conversão isoladamente causam cada stall longo. O perfil habilita FPS como diagnóstico e não é benchmark de gameplay.

Logs, cenário e captura final estão em `build/switch-validation/artifacts/native-release-readback-profile-blocker-20261203/`. Próximos gates: corrigir o fluxo de perfil/OSK para alcançar uma partida e resolver a fila/fence do Deko3D; então medir quadros guest distintos durante movimento. O objetivo continua sendo sustentar pelo menos 25 FPS reais em gameplay.

## Contrato do cartão corrigido e retorno à OSK — 3 de dezembro de 2026

O Release atualizado `c88cb7d74d922a7a39e02d5072b619fd141e404720e3df1015d7e4547c2bd31c` corrige `sceMcGetInfo`: para cartão formatado o campo `formatted` vale 1, mas o resultado de `sceMcSync` é sucesso 0; para cartão não formatado, o resultado é -2 e o espaço livre é zero. O teste C++ focado cobre ambos os estados e passou. A tela do Ryujinx passou de `---KB` para `8190KB`, confirmando a correção visual.

O cenário agora alcança a OSK do jogo e já inseriu caracteres no campo do perfil, mas ainda não confirmou o perfil nem carregou um mapa. As janelas estáveis do menu continuam em cerca de 5–9 guest flips/s e ~32–34 ms de readback GS; durante a navegação há stalls de vários segundos. Uma validação estendida está em andamento. Nenhum destes valores é FPS de gameplay e o alvo de 25 quadros/s segue aberto.

Evidências iniciais (NRO, logs e captura da OSK) estão em `build/switch-validation/artifacts/native-mc-getinfo-contract-fix-20261203/`. O ensaio anterior de 360 s terminou na navegação antes do submit; ele substitui a hipótese anterior de que a OSK não abria no NRO `ff59…` apenas para o candidato novo `c88…`.
