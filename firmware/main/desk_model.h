#pragma once
#include <stdbool.h>
#include <stdint.h>

#define DESK_MAX_AGENTS 40
#define DESK_MAX_ITEMS 8
#define DESK_MAX_QUESTIONS 3
#define DESK_MAX_OPTIONS 4
#define DESK_MAX_MESSAGES 3
#define DESK_MAX_FOLDERS 16

typedef enum { DESK_IDLE, DESK_WORKING, DESK_WAITING, DESK_FAILED } desk_state_t;

typedef struct {
    char id[64], name[49], title[49], preview[161], ts[8], avatar[9]; /* OpenBot ids: "agent-" + uuid */
    uint32_t color;
    uint16_t unread;
    uint8_t state;
} desk_agent_t;

typedef enum { DESK_APPROVAL, DESK_QUESTION, DESK_REPLY } desk_kind_t;

typedef struct {
    char id[64], text[161];
    char options[DESK_MAX_OPTIONS][41];
    uint8_t n_options;
    bool multi;
} desk_question_t;

typedef struct {
    char text[161];
    bool me;
} desk_message_t;

/* Something that needs the owner: an approval, an agent question, or an unread reply. */
typedef struct {
    char id[128], agent[64], title[97], detail[161], approval_kind[16];
    int64_t created; /* epoch s, 0 = unknown */
    uint8_t kind, n_questions, n_messages;
    bool truncated; /* more questions or options than the Desk holds: answer on the computer */
    desk_question_t questions[DESK_MAX_QUESTIONS];
    desk_message_t messages[DESK_MAX_MESSAGES];
} desk_item_t;

typedef struct {
    char name[49];
    uint8_t first, count;
} desk_folder_t;

/* Agents come out ordered by folder (folder order, then member order), then
 * agents in no folder in snapshot order. Strings are cut on UTF-8 boundaries. */
typedef struct {
    uint32_t rev;
    int64_t now; /* bridge clock, epoch s */
    uint8_t n_agents, n_items, n_folders;
    uint16_t pending_total; /* all items waiting at the bridge (it sends 8); 0 from an old bridge */
    desk_agent_t agents[DESK_MAX_AGENTS];
    desk_item_t items[DESK_MAX_ITEMS];
    desk_folder_t folders[DESK_MAX_FOLDERS];
} desk_model_t;

bool desk_model_parse(const char *json, desk_model_t *out);
struct cJSON;
bool desk_model_from_json(const struct cJSON *root, desk_model_t *out);
int desk_model_working(const desk_model_t *m);
const desk_agent_t *desk_model_agent(const desk_model_t *m, const char *id);

#define DESK_CHAT_MAX 8

/* The selected agent's last messages (bridge "chat" reply to "open"), oldest first. */
typedef struct {
    char text[321], ts[6];
    bool me;
} desk_chat_msg_t;

typedef struct {
    char agent[64];
    uint8_t n;
    desk_chat_msg_t messages[DESK_CHAT_MAX];
} desk_chat_t;

bool desk_chat_parse(const char *json, desk_chat_t *out);

typedef struct {
    bool degraded;
    char detail[24];
} desk_status_t;
bool desk_status_parse(const char *json, desk_status_t *out);

/* Hash of everything the screen shows (not rev/now): equal hashes mean no rebuild is needed.
 * details: the agent grid is on screen (previews, times, titles, folders count too). */
uint32_t desk_model_view_hash(const desk_model_t *m, bool details);
