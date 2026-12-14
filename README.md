# Controle de irrigação com FreeRTOS: Intel Galileo Gen 2

Sistema de irrigação automática em tempo real, feito com FreeRTOS na placa Intel Galileo Gen 2. O programa lê temperatura, umidade do solo e nível de água, decide quando ligar a bomba e mostra o estado pelo monitor serial e por LEDs.

Projeto desenvolvido para a disciplina BCC722 (Programação de Sistemas em Tempo Real), Engenharia de Controle e Automação, UFOP.

## Funcionalidades

- Leitura periódica (1 s) de temperatura, umidade do solo e nível de água.
- Limiar de umidade para ligar a bomba que depende da temperatura:
  - abaixo de 20 °C: 25 %
  - de 20 °C a 25 °C: 30 %
  - a partir de 25 °C: 35 %
- Histerese de 20 % entre ligar e desligar a bomba, para evitar acionamentos repetidos.
- Bomba nunca liga sem água no tanque.
- Limite de 30 s de funcionamento contínuo, seguido de 60 s de descanso.
- Log no monitor serial a cada 2 s.

## Hardware

| Componente | Função | Ligação no código |
|---|---|---|
| Intel Galileo Gen 2 | Controlador principal | — |
| Sensor capacitivo de umidade do solo | Umidade do solo | ADC canal 0 |
| LM35 | Temperatura | ADC canal 1 |
| Sensor de água analógico (módulo S/+/-) | Presença de água | ADC canal 2 |
| Módulo de relé | Acionamento da bomba | GPIO 0 (ativo em LOW) |
| LED verde | Bomba ligada | GPIO 1 |
| LED vermelho | Tanque vazio | GPIO 2 |

Os números de GPIO e de canal são lógicos. Confirme no manual da placa o pino físico correspondente a cada um.

## Arquitetura

O programa usa três tarefas FreeRTOS, trocando dados por filas de tamanho 1 (sempre o dado mais recente):

| Tarefa | Prioridade | Período | Função |
|---|---|---|---|
| TarefaSensores | 2 | 1 s | Lê os sensores e envia para a fila de leitura |
| TarefaControle | 3 | Ao receber leitura | Decide ligar ou desligar a bomba e atualiza relé e LEDs |
| TarefaLog | 1 | 2 s | Imprime o estado no monitor serial |

## Estrutura do repositório


.
├── README.md
├── galileo/
│   ├── main.c          # Programa principal (tarefas, leituras e controle)
│   └── GPIO_I2C.c      # Driver de GPIO (com vGalileoGetGPIOBitLevel, se necessário)
└── nano/
    └── irrigacao_nano.ino   # Versão para Arduino Nano com FreeRTOS


## Pré-requisitos (versão Galileo)

- Windows com *Git* e *MSYS2* instalados.
- Toolchain *i686-elf-gcc* (com i686-elf-ld e i686-elf-objcopy), conforme o guia OSDev.
- *Eclipse IDE for Embedded C/C++ Developers* (opcional, se preferir compilar pela IDE).
- Código-fonte do FreeRTOS com o port da Galileo (IA32_flat_GCC_Galileo_Gen_2).
- microSD com GRUB, preparado conforme o manual da Galileo.

## Como obter o FreeRTOS

O kernel não está neste repositório. Baixe-o com os submódulos:


git clone --recurse-submodules https://github.com/FreeRTOS/FreeRTOS.git


Se a pasta Source ficar vazia, rode:


git submodule update --init --recursive


Caso a versão atual não tenha o port IA32_flat, use uma versão histórica (ex.: 9.0.0), disponível no SourceForge.

## Como compilar

1. Copie galileo/main.c para a pasta Demo/IA32_flat_GCC_Galileo_Gen_2 do FreeRTOS, substituindo o main.c original.
2. Adicione GPIO_I2C.c ao projeto, ou compile-o junto.
3. Compile pelo Eclipse (Build Project) ou pelo terminal MSYS2 com make.
4. Confirme o resultado:


i686-elf-readelf -h RTOSDemo.elf


A saída deve indicar Intel 80386.

## Como executar na placa

1. Copie o RTOSDemo.elf gerado para a pasta kernel do microSD, substituindo o arquivo anterior.
2. Insira o microSD na Galileo e ligue a placa.
3. Selecione a entrada do FreeRTOS no menu do GRUB.
4. Abra o monitor serial (PuTTY ou Tera Term) com *115200 bps, 8N1*.

Exemplo de saída:


T=24.6C | Umidade=38% | Limiar=30% | Bomba=desligada | Tanque=OK


## Calibração

Antes de usar, calibre os três sensores com a alimentação e a referência do ADC da sua placa:

- *Umidade do solo:* meça o valor bruto no ar (CAL_SECO) e na água (CAL_UMIDO).
- *Nível de água:* meça o valor bruto seco e submerso, e defina NIVEL_LIMIAR_AGUA entre os dois.
- *Temperatura:* confirme ADC_VREF_MV e a resolução (ADC_RESOLUCAO) no datasheet.

## Pontos pendentes

- *Driver de ADC:* a função galileo_analog_read(uint32_t canal) precisa ser implementada com o driver de conversor analógico da placa. Sem ela, o programa não compila.
- *Mapeamento de pinos:* confirme os GPIOs e canais físicos no manual antes de ligar a bomba.
- *Sensor de água:* as trilhas de cobre se desgastam com a água. Ligue o sensor só quando necessário ou troque-o periodicamente.

## Versão Arduino Nano

A pasta nano/ tem a versão do mesmo controle para o Arduino Nano, com FreeRTOS pela biblioteca Arduino_FreeRTOS (feilipu). Ela usa as mesmas regras de controle, com leituras de 10 bits e saída pelo Monitor Serial a 9600 bps.



