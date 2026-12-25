#include <emberkv/emberkv.h>

#include <stdio.h>

static ember_status move_credits(ember_db *db)
{
    ember_batch *batch;
    ember_status status = ember_batch_create(&batch);
    if (status != EMBER_OK) {
        return status;
    }
    status = ember_batch_put(batch, "account:ada", 11, "70", 2);
    if (status == EMBER_OK) {
        status = ember_batch_put(batch, "account:grace", 13, "130", 3);
    }
    if (status == EMBER_OK) {
        status = ember_write(db, batch);
    }
    ember_batch_destroy(batch);
    return status;
}

static ember_status print_accounts(ember_db *db)
{
    ember_iterator *iterator;
    const void *key;
    const void *value;
    size_t key_size;
    size_t value_size;
    ember_status status = ember_iterator_create(db, "account:", 8, &iterator);
    if (status != EMBER_OK) {
        return status;
    }
    while ((status = ember_iterator_next(iterator, &key, &key_size, &value, &value_size)) == EMBER_OK) {
        printf("%.*s = %.*s\n", (int)key_size, (const char *)key, (int)value_size, (const char *)value);
    }
    ember_iterator_destroy(iterator);
    return status == EMBER_NOT_FOUND ? EMBER_OK : status;
}

int main(void)
{
    ember_db *db;
    ember_status status = ember_open("quickstart-store", NULL, &db);
    if (status == EMBER_OK) {
        status = move_credits(db);
        if (status == EMBER_OK) {
            status = print_accounts(db);
        }
        ember_status close_status = ember_close(db);
        status = status == EMBER_OK ? close_status : status;
    }
    if (status != EMBER_OK) {
        fprintf(stderr, "emberkv: %s\n", ember_status_string(status));
        return 1;
    }
    return 0;
}
