# InkOS

Firmware para o Xteink X3 e o X4 original. O InkOS reúne o leitor de EPUB, o calendário sob demanda, o registro de hábitos e o Pomodoro na tela inicial com carrossel de livros recentes.

Na tela inicial, Cima e Baixo alternam entre o carrossel e a barra de atalhos. Esquerda e Direita percorrem as últimas três leituras ou os atalhos **Recentes**, **Progresso**, **Apps**, **Transf.** e **Ajustes**, conforme a área selecionada. A grade **Apps** reúne Calendário, Hábitos, Pomodoro, Biblioteca e Arquivos. Plugins ou OPDS também aparecem quando configurados.

## Primeira instalação no X4

1. Baixe o arquivo **inkos-x4.bin** na [última release do InkOS](https://github.com/astraygunpla/ink-os/releases/latest).
2. Conecte o X4 por USB-C e acorde o aparelho. Abra o [instalador do CrossPoint](https://crosspointreader.com/#flash-tools), selecione **X4** e use **Custom .bin**.
3. Se o X4 já usa CrossPoint e oferece atualização pelo microSD, também é possível copiar o binário para o cartão e abrir **Configurações → System → Atualização de firmware via cartão SD** no CrossPoint em português, ou **Settings → System → SD Card Firmware Update** em inglês.

## Xteink X3

O alvo `gh_release` também compila para o X3 original, incluindo as unidades com controlador UC8279. O firmware seleciona automaticamente o perfil X3 ou X4 ao iniciar. A interface inicial, Calendário, Hábitos e Pomodoro usam os mesmos controles nos dois modelos.

A partir da v1.0.2, o arquivo **inkos-x4.bin** da [última release](https://github.com/astraygunpla/ink-os/releases/latest) também é compatível com o X3. Para instalar sobre o CrossPoint, copie esse arquivo para o microSD e abra **Settings → System → SD Card Firmware Update**. Se o seu CrossPoint não oferecer essa opção, conecte o X3 por USB-C e acorde o aparelho. No [instalador web do CrossPoint](https://crosspointreader.com/#flash-tools), selecione **X3** e **Custom .bin**, depois escolha o mesmo arquivo. Após a instalação, as próximas releases podem ser consultadas pelo Wi-Fi no InkOS.

## Atualizações por Wi-Fi

No InkOS, abra **Configurações → Sistema → Verificar atualizações**. Em inglês, o caminho é **Settings → System → Check for Updates**. Conecte-se a uma rede Wi-Fi com acesso à internet e ao serviço de horário, e confirme a instalação quando uma versão estável mais nova aparecer. O firmware consulta apenas as releases deste repositório. Ele usa o microSD para baixar e verificar a imagem antes de gravá-la na partição alternativa e reiniciar. Deixe espaço livre no cartão e mantenha o aparelho ligado até a conclusão.

Edite o valor version em platformio.ini para publicar uma nova versão, por exemplo 1.0.3. Faça o commit, envie-o ao GitHub e publique a tag com o mesmo número.

    git push origin main
    git tag v1.0.3
    git push origin v1.0.3

O GitHub Actions compila, testa e publica a release com o binário. Se o envio da tag não iniciar a compilação, abra **Actions → Publish InkOS for Xteink X3 and X4 → Run workflow** e informe a tag existente. O X3 e o X4 encontram a atualização após a publicação, na próxima consulta manual.

## Calendário

Crie a pasta .productivity na raiz do microSD e grave o endereço HTTPS do feed iCalendar em .productivity/calendar.url, em uma única linha. No Google Calendar, use o endereço iCal secreto e mantenha-o no cartão.

Abra **Calendário** e pressione **Sincronizar**. Fora de uma consulta, a agenda usa a cópia local e segue o repouso normal. O cache comporta até 24 ocorrências dos próximos 30 dias. A agenda mantém a cópia anterior se a consulta falhar. Pressione Voltar para cancelar uma consulta.

O fuso inicial é America/Sao_Paulo, UTC−03:00. Para mudar, crie .productivity/calendar-zone.txt com o identificador iCalendar na primeira linha e o deslocamento fixo em minutos na segunda. Algumas regras avançadas de recorrência e fusos diferentes podem deixar a lista parcial. Cada feed pode ter até 2 MiB.

## Hábitos e Pomodoro

Em **Hábitos**, adicione até oito itens e marque os dias pelos botões do aparelho. Os registros ficam no microSD. Confira a data indicada ao voltar do repouso.

Em **Pomodoro**, os períodos iniciais são 25 minutos de foco, 5 de pausa curta e 15 de pausa longa. Os botões laterais movem a seleção e **Escolher** aciona o controle destacado. São quatro etapas de foco, cada uma seguida por uma pausa, com a pausa longa ao fim da quarta. Antes de iniciar ou ao terminar uma etapa, Esquerda/Direita percorrem a faixa de etapas. Em **Configurações**, ajuste as durações entre 1 e 90 minutos com Esquerda/Direita e selecione **Salvar**. O botão Voltar descarta as alterações pendentes. As durações salvas ficam no microSD. O visor atualiza os segundos enquanto o timer conta e o repouso automático fica suspenso.

## Compilar

Use o pioarduino Core 6.1.19. O [guia de compilação](docs/contributing/getting-started.md) explica a preparação do ambiente.

    git submodule update --init --recursive
    pio run -e gh_release

O binário fica em .pio/build/gh_release/firmware.bin.

O InkOS é baseado no [CrossPoint Reader 2.0.0](https://github.com/crosspoint-reader/crosspoint-reader/tree/2.0.0) e distribuído sob a [licença MIT](LICENSE).
