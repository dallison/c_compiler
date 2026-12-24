// Binary search tree used by a few GNU utilities. Compiled into libc.

#include <search.h>
#include <stdlib.h>

struct node {
  const void* key;
  struct node* left;
  struct node* right;
};

void* tsearch(const void* key, void** rootp,
              int (*compar)(const void*, const void*)) {
  struct node* node;
  if (rootp == NULL || compar == NULL) return NULL;
  while (*rootp != NULL) {
    node = (struct node*)*rootp;
    int cmp = compar(key, node->key);
    if (cmp == 0) return node;
    rootp = cmp < 0 ? (void**)&node->left : (void**)&node->right;
  }
  node = (struct node*)malloc(sizeof(*node));
  if (node == NULL) return NULL;
  node->key = key;
  node->left = NULL;
  node->right = NULL;
  *rootp = node;
  return node;
}

void* tfind(const void* key, void* const* rootp,
            int (*compar)(const void*, const void*)) {
  if (rootp == NULL || compar == NULL) return NULL;
  while (*rootp != NULL) {
    struct node* node = (struct node*)*rootp;
    int cmp = compar(key, node->key);
    if (cmp == 0) return node;
    rootp = cmp < 0 ? (void* const*)&node->left : (void* const*)&node->right;
  }
  return NULL;
}

void* tdelete(const void* key, void** rootp,
              int (*compar)(const void*, const void*)) {
  struct node* parent = NULL;
  struct node** link;
  if (rootp == NULL || compar == NULL) return NULL;
  link = (struct node**)rootp;
  while (*link != NULL) {
    struct node* node = *link;
    int cmp = compar(key, node->key);
    if (cmp == 0) {
      struct node* replacement;
      if (node->left == NULL) {
        replacement = node->right;
      } else if (node->right == NULL) {
        replacement = node->left;
      } else {
        struct node** succ = &node->right;
        while ((*succ)->left != NULL) succ = &(*succ)->left;
        replacement = *succ;
        *succ = replacement->right;
        replacement->left = node->left;
        replacement->right = node->right;
      }
      *link = replacement;
      free(node);
      return parent != NULL ? parent : (void*)1;
    }
    parent = node;
    link = cmp < 0 ? &node->left : &node->right;
  }
  return NULL;
}

static void twalk_rec(const struct node* node,
                      void (*action)(const void*, VISIT, int), int depth) {
  if (node == NULL) return;
  if (node->left == NULL && node->right == NULL) {
    action(node, leaf, depth);
    return;
  }
  action(node, preorder, depth);
  twalk_rec(node->left, action, depth + 1);
  action(node, postorder, depth);
  twalk_rec(node->right, action, depth + 1);
  action(node, endorder, depth);
}

void twalk(const void* root, void (*action)(const void*, VISIT, int)) {
  if (action == NULL) return;
  twalk_rec((const struct node*)root, action, 0);
}

void tdestroy(void* root, void (*free_node)(void*)) {
  struct node* node = (struct node*)root;
  if (node == NULL) return;
  tdestroy(node->left, free_node);
  tdestroy(node->right, free_node);
  if (free_node != NULL) free_node((void*)node->key);
  free(node);
}
