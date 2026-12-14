/* =============================================================================
 * Controle de irrigação - Intel Galileo Gen 2 (FreeRTOS)
 * Temperatura: LM35 | Umidade: sensor capacitivo | Bomba: relé
 * Nível: sensor de água analógico | LEDs: bomba ligada e tanque vazio
 * O limiar de ligar a bomba depende da temperatura.
 * =============================================================================
 */

#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "GPIO_I2C.h"

/* Saída serial do port FreeRTOS para Galileo Gen 2 */
extern void galileo_print(const char *mensagem);

/* A IMPLEMENTAR: leitura bruta de um canal do ADC da placa (0 a 4095 em 12 bits) */
extern uint32_t galileo_analog_read(uint32_t canal);

/* ----- Pinos digitais (GPIO do controlador IOH, números de 0 a 9) -----
   Confirme no manual qual pino físico corresponde a cada número. */
#define PIN_RELE        0
#define PIN_LED_BOMBA   1
#define PIN_LED_VAZIO   2

#define RELE_ATIVO_LOW  1       /* 1 se o módulo liga com LOW; 0 se liga com HIGH */

/* ----- Canais do ADC (confirme a numeração no driver da placa) ----- */
#define CANAL_UMIDADE   0
#define CANAL_LM35      1
#define CANAL_NIVEL     2       /* sinal S do sensor de água */

/* ----- ADC (confirme no datasheet da placa) ----- */
#define ADC_RESOLUCAO   4095    /* 12 bits */
#define ADC_VREF_MV     3300    /* tensão de referência em mV */

/* Calibração do sensor capacitivo em leituras de 12 bits*/
#define CAL_SECO        2360
#define CAL_UMIDO       1200

/* Limiar do sensor de água, em leituras de 12 bits.
   Acima deste valor, considera-se que há água. */
#define NIVEL_LIMIAR_AGUA   1500

/* ----- Limiar de umidade por faixa de temperatura (em % para ligar) ----- */
#define LIMIAR_FRIO_DECIMOS     200   /* abaixo de 20,0 °C */
#define LIMIAR_QUENTE_DECIMOS   250   /* a partir de 25,0 °C */

#define UMIDADE_FRIO    20    /* menor que 20 °C */
#define UMIDADE_MEIO    25    /* de 20 °C a menos de 25 °C */
#define UMIDADE_QUENTE  30    /* a partir de 25 °C */

/* Margem entre ligar e desligar a bomba (histerese), em % */
#define MARGEM_DESLIGAR 10

/* Tempos */
#define PERIODO_LEITURA_MS  1000
#define PERIODO_LOG_MS      2000
#define CICLOS_MAX_BOMBA    30  /* 30 ciclos de 1 s = 30 s ligada, no máximo */
#define CICLOS_DESCANSO     60  /* 60 s de espera após atingir o limite */

/* ----- Dados entre tarefas ----- */
typedef struct {
    int32_t temperatura;    /* décimos de °C */
    int32_t umidade;        /* % (0 a 100)   */
    int32_t temAgua;        /* 1 = com água  */
} Leitura;

typedef struct {
    int32_t temperatura;
    int32_t umidade;
    int32_t limiar;         /* limiar atual para ligar a bomba, em % */
    int32_t temAgua;
    int32_t bomba;
} Status;

static QueueHandle_t filaLeitura;
static QueueHandle_t filaStatus;
static volatile int32_t bombaLigada = 0;

/* ----- Funções auxiliares ----- */

static int32_t limita(int32_t v, int32_t minimo, int32_t maximo)
{
    if (v < minimo) return minimo;
    if (v > maximo) return maximo;
    return v;
}

static int32_t limiarLigarPorTemperatura(int32_t temp_decimos)
{
    if (temp_decimos < LIMIAR_FRIO_DECIMOS)   return UMIDADE_FRIO;
    if (temp_decimos < LIMIAR_QUENTE_DECIMOS) return UMIDADE_MEIO;
    return UMIDADE_QUENTE;
}

static void escreveRele(int32_t ligado)
{
    uint32_t nivel;

    if (RELE_ATIVO_LOW)
        nivel = ligado ? LOW : HIGH;
    else
        nivel = ligado ? HIGH : LOW;

    vGalileoSetGPIOBitLevel(PIN_RELE, nivel);
}

static void escreveLed(uint32_t pino, int32_t ligado)
{
    vGalileoSetGPIOBitLevel(pino, ligado ? HIGH : LOW);
}

static void imprimeInt(int32_t v)
{
    char buf[12];
    int i = 11;
    int neg = (v < 0);
    uint32_t u = neg ? (uint32_t)(-v) : (uint32_t)v;

    buf[i] = '\0';
    do {
        buf[--i] = (char)('0' + (u % 10));
        u /= 10;
    } while (u > 0);

    if (neg) buf[--i] = '-';
    galileo_print(&buf[i]);
}

/* Imprime décimos como "25.3" */
static void imprimeDecimal(int32_t decimos)
{
    int32_t frac = decimos % 10;

    imprimeInt(decimos / 10);
    galileo_print(".");
    imprimeInt(frac < 0 ? -frac : frac);
}

/* ----- Leituras ----- */

static int32_t lerTemperatura(void)
{
    /* LM35: 10 mV por °C. Em décimos de °C, o valor é igual a mV. */
    uint32_t raw = galileo_analog_read(CANAL_LM35);
    return (int32_t)((raw * ADC_VREF_MV) / ADC_RESOLUCAO);
}

static int32_t lerUmidade(void)
{
    int32_t raw = (int32_t)galileo_analog_read(CANAL_UMIDADE);
    int32_t u = (raw - CAL_SECO) * 100 / (CAL_UMIDO - CAL_SECO);
    return limita(u, 0, 100);
}

static int32_t lerTemAgua(void)
{
    /* Sensor analógico: quanto mais água, maior a leitura */
    int32_t raw = (int32_t)galileo_analog_read(CANAL_NIVEL);
    return (raw > NIVEL_LIMIAR_AGUA);
}

/* ----- Tarefa 1: sensores (prioridade 2) ----- */
static void TarefaSensores(void *pv)
{
    TickType_t ultimo = xTaskGetTickCount();
    const TickType_t periodo = pdMS_TO_TICKS(PERIODO_LEITURA_MS);
    Leitura d;

    (void)pv;

    for (;;) {
        d.temperatura = lerTemperatura();
        d.umidade     = lerUmidade();
        d.temAgua     = lerTemAgua();

        xQueueOverwrite(filaLeitura, &d);   /* sempre o dado mais recente */
        vTaskDelayUntil(&ultimo, periodo);  /* período fixo */
    }
}

/* ----- Tarefa 2: controle (prioridade 3) ----- */
static void TarefaControle(void *pv)
{
    Leitura d;
    Status s;
    uint32_t ciclosLigada = 0;
    uint32_t ciclosDescanso = 0;

    (void)pv;

    for (;;) {
        xQueueReceive(filaLeitura, &d, portMAX_DELAY);

        if (ciclosDescanso > 0) ciclosDescanso--;

        /* Limiar depende da temperatura atual */
        int32_t ligar   = limiarLigarPorTemperatura(d.temperatura);
        int32_t desligar = ligar + MARGEM_DESLIGAR;

        int32_t precisa = bombaLigada ? (d.umidade < desligar)
                                      : (d.umidade < ligar);

        int32_t tempoEsgotado = bombaLigada && (ciclosLigada >= CICLOS_MAX_BOMBA);
        if (tempoEsgotado) ciclosDescanso = CICLOS_DESCANSO;

        int32_t pode = d.temAgua && (ciclosDescanso == 0) && !tempoEsgotado;
        int32_t novo = precisa && pode;

        if (novo) ciclosLigada = bombaLigada ? ciclosLigada + 1 : 1;
        else      ciclosLigada = 0;

        bombaLigada = novo;

        escreveRele(bombaLigada);
        escreveLed(PIN_LED_BOMBA, bombaLigada);
        escreveLed(PIN_LED_VAZIO, !d.temAgua);

        s.temperatura = d.temperatura;
        s.umidade     = d.umidade;
        s.limiar      = ligar;
        s.temAgua     = d.temAgua;
        s.bomba       = bombaLigada;
        xQueueOverwrite(filaStatus, &s);
    }
}

/* ----- Tarefa 3: log (prioridade 1) ----- */
static void TarefaLog(void *pv)
{
    Status s;

    (void)pv;

    for (;;) {
        if (xQueuePeek(filaStatus, &s, portMAX_DELAY) == pdTRUE) {
            galileo_print("T=");
            imprimeDecimal(s.temperatura);
            galileo_print("C | Umidade=");
            imprimeInt(s.umidade);
            galileo_print("% | Limiar=");
            imprimeInt(s.limiar);
            galileo_print("% | Bomba=");
            galileo_print(s.bomba ? "LIGADA" : "desligada");
            galileo_print(" | Tanque=");
            galileo_print(s.temAgua ? "OK\r\n" : "VAZIO\r\n");
        }
        vTaskDelay(pdMS_TO_TICKS(PERIODO_LOG_MS));
    }
}

/* ----- Função principal ----- */
int main(void)
{
    /* Inicializa o controlador GPIO uma única vez */
    vGalileoInitializeGpioController();

    /* Saídas: começam desligadas */
    vGalileoSetGPIOBitLevel(PIN_RELE, RELE_ATIVO_LOW ? HIGH : LOW);
    vGalileoSetGPIOBitDirection(PIN_RELE, GPIO_OUTPUT);

    vGalileoSetGPIOBitLevel(PIN_LED_BOMBA, LOW);
    vGalileoSetGPIOBitDirection(PIN_LED_BOMBA, GPIO_OUTPUT);

    vGalileoSetGPIOBitLevel(PIN_LED_VAZIO, LOW);
    vGalileoSetGPIOBitDirection(PIN_LED_VAZIO, GPIO_OUTPUT);

    filaLeitura = xQueueCreate(1, sizeof(Leitura));
    filaStatus  = xQueueCreate(1, sizeof(Status));

    xTaskCreate(TarefaSensores, "Sensores", 256, NULL, 2, NULL);
    xTaskCreate(TarefaControle, "Controle", 256, NULL, 3, NULL);
    xTaskCreate(TarefaLog,      "Log",      256, NULL, 1, NULL);

    vTaskStartScheduler();

    for (;;) { }

    return 0;
}
